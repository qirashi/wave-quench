#include "main_window.h"

#include "bank_reparse.h"

#include "application.h"
#include "busy_bar.h"
#include "card.h"
#include "changes_view.h"
#include "contents_view.h"
#include "event_search_dialog.h"
#include "events_list.h"
#include "explorer_view.h"
#include "fnv_dialog.h"
#include "gui_text.h"
#include "log_view.h"
#include "media_actions.h"
#include "name_bases_dialog.h"
#include "open_dialogs.h"
#include "playback.h"
#include "problems_view.h"
#include "project_actions.h"
#include "property_editor.h"
#include "qt_text.h"
#include "search_view.h"
#include "session.h"
#include "sound_converter.h"
#include "style.h"
#include "title_bar.h"
#include "transport.h"
#include "transport_parts.h"
#include "version_compare_dialog.h"
#include "welcome_page.h"
#include "xorpad_bases_dialog.h"
#include "xorpad_store.h"
#include "xorpad_tool_dialog.h"

#include "core/files.h"
#include "icons/icons.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyleHints>
#include <QStyleOptionComboBox>
#include <QTabBar>
#include <QTextEdit>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <functional>
#include <utility>
#include <vector>

namespace wq::gui {
namespace {

const QString kOpenFolder = QStringLiteral("open");
const QString kSoundFolder = QStringLiteral("sound");
const QString kModProjectFolder = QStringLiteral("mod-project");
const QString kGeometryKey = QStringLiteral("ui/geometry");
const QString kStateKey = QStringLiteral("ui/state");
const QString kCenterStateKey = QStringLiteral("ui/centerState");
const QString kBreadcrumbsKey = QStringLiteral("ui/navigationBreadcrumbs");
constexpr int kMixingDelayMs = 300;  // the wave of a .wem is ready sooner
// The layout of the widgets; a state saved by another version is dropped.
constexpr int kLayoutVersion = 5;
enum ExportDockPage { ChangesPage, ProblemsPage };

class CardDock final : public QDockWidget {
public:
    explicit CardDock(QWidget* parent) : QDockWidget(parent) { setAttribute(Qt::WA_TranslucentBackground); }

protected:
    void paintEvent(QPaintEvent* event) override {
        // The card's title and body paint the rounded border on the transparent window.
        if (!isFloating()) {
            QDockWidget::paintEvent(event);
        }
    }
};

class CenterWorkspace final : public QMainWindow {
public:
    CenterWorkspace(MainWindow* owner, QList<QAction*> welcome_actions)
        : QMainWindow(owner, Qt::Widget), owner_(owner), welcome_actions_(std::move(welcome_actions)) {
        setWindowFlags(Qt::Widget);
        setObjectName(QStringLiteral("centerWorkspace"));
        setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);
        setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::South);
    }

    QMenu* createPopupMenu() override { return owner_->createPopupMenu(); }

protected:
    void paintEvent(QPaintEvent* event) override {
        QMainWindow::paintEvent(event);
        for (auto* dock : findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
            if (dock->isVisible() && !dock->isFloating()) {
                return;
            }
        }
        paint_welcome(*this, contentsRect(), welcome_actions_, WelcomeSurface::Workspace);
    }

private:
    MainWindow* owner_;
    QList<QAction*> welcome_actions_;
};

bool breadcrumbs_visible() {
    return settings().value(kBreadcrumbsKey, true).toBool();
}

enum class XorpadSource { Cancel, Library, File, Recover };

struct XorpadSelection {
    XorpadSource source = XorpadSource::Cancel;
    QString file;
    QString folder;
};

const QString kLastXorpadFolder = QStringLiteral("ui/lastXorpadFolder");
const QString kXorpadPickerSize = QStringLiteral("ui/xorpadPickerSize");

XorpadSelection pick_xorpad(QMainWindow* parent, bool replacing) {
    XorpadSelection selection;
    QDialog box(parent);
    box.setWindowTitle(tx(Text::XorpadPickerTitle));
    box.resize(settings().value(kXorpadPickerSize, QSize(600, 400)).toSize());
    auto* layout = new QVBoxLayout(&box);
    auto* question =
        new QLabel(tx(replacing ? Text::SessionReplaceXorpadQuestion : Text::SessionChooseXorpadQuestion), &box);
    question->setWordWrap(true);
    layout->addWidget(question);

    auto* filter = new QLineEdit(&box);
    filter->setPlaceholderText(tx(Text::XorpadFilterLibrary));
    layout->addWidget(filter);
    auto* keys = new QListWidget(&box);
    layout->addWidget(keys, 1);
    const auto previous = settings().value(kLastXorpadFolder).toString();
    for (const auto& entry : list_xorpads()) {
        const QString file_path = qs(entry.file);
        auto* item = new QListWidgetItem(icons::get(QStringLiteral("folder")), entry.name, keys);
        item->setData(Qt::UserRole, file_path);
        item->setData(Qt::UserRole + 1, entry.key);
        item->setToolTip(QDir::toNativeSeparators(file_path));
        if (entry.key == previous || file_path == previous || (entry.name == previous && !keys->currentItem())) {
            keys->setCurrentItem(item);
        }
    }
    if (keys->count() == 0) {
        filter->setEnabled(false);
        layout->addWidget(new QLabel(tx(Text::XorpadEmptyLibrary), &box));
    }

    auto* sources = new QHBoxLayout;
    auto* open = new QPushButton(tx(Text::SessionChooseXorpad), &box);
    auto* recover = new QPushButton(tx(Text::SessionRecoverXorpad), &box);
    sources->addWidget(open);
    sources->addWidget(recover);
    layout->addLayout(sources);
    auto* hint = new QLabel(tx(Text::SessionXorpadRecoveryHint), &box);
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color: %1").arg(colors::muted().name()));
    layout->addWidget(hint);

    auto* footer = new QHBoxLayout;
    auto* help = new QPushButton(icons::get(QStringLiteral("info")), tx(Text::SessionXorpadHelp), &box);
    help->setFlat(true);
    QObject::connect(help, &QPushButton::clicked, &box, [] {
        const auto url = QStringLiteral("https://github.com/qirashi/wave-quench/blob/main/docs/xorpad%1.md")
                             .arg(ui_language() == Language::Russian ? QString() : QStringLiteral(".en"));
        QDesktopServices::openUrl(QUrl(url));
    });
    footer->addWidget(help);
    footer->addStretch();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &box);
    auto* apply = buttons->addButton(tx(Text::XorpadApplyKey), QDialogButtonBox::AcceptRole);
    apply->setDefault(true);
    footer->addWidget(buttons);
    layout->addLayout(footer);

    const auto update_selection = [keys, apply] {
        const auto* item = keys->currentItem();
        apply->setEnabled(item && !item->isHidden());
    };
    QObject::connect(keys, &QListWidget::currentItemChanged, &box, update_selection);
    QObject::connect(filter, &QLineEdit::textChanged, &box, [keys, update_selection](const QString& text) {
        for (int i = 0; i < keys->count(); ++i) {
            auto* item = keys->item(i);
            item->setHidden(!item->text().contains(text, Qt::CaseInsensitive));
        }
        update_selection();
    });
    const auto select_local = [&box, &selection](const QListWidgetItem* item) {
        if (item && !item->isHidden()) {
            selection = {XorpadSource::Library, item->data(Qt::UserRole).toString(),
                         item->data(Qt::UserRole + 1).toString()};
            box.accept();
        }
    };
    QObject::connect(keys, &QListWidget::itemDoubleClicked, &box, select_local);
    QObject::connect(apply, &QPushButton::clicked, &box, [keys, select_local] { select_local(keys->currentItem()); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &box, &QDialog::reject);
    QObject::connect(open, &QPushButton::clicked, &box, [&box, &selection] {
        selection.source = XorpadSource::File;
        box.accept();
    });
    QObject::connect(recover, &QPushButton::clicked, &box, [&box, &selection] {
        selection.source = XorpadSource::Recover;
        box.accept();
    });
    update_selection();
    if (filter->isEnabled()) {
        filter->setFocus();
    }
    box.exec();
    settings().setValue(kXorpadPickerSize, box.size());
    return selection;
}

std::optional<Session::ChosenXorpad> choose_xorpad(QMainWindow* parent, bool replacing,
                                                    const Session::RecoverXorpad& recover, Session& session) {
    const auto title = tx(Text::SessionChooseXorpad);
    for (;;) {
        const auto selection = pick_xorpad(parent, replacing);
        if (selection.source == XorpadSource::Cancel) {
            return std::nullopt;
        }
        if (selection.source == XorpadSource::Recover) {
            auto* status = parent->statusBar();
            status->showMessage(tx(Text::SessionRecoveringXorpad));
            QEventLoop loop;
            QFutureWatcher<std::vector<wwiser::XorpadCandidate>> watcher;
            QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
            watcher.setFuture(QtConcurrent::run(recover));
            if (!watcher.isFinished()) {
                loop.exec(QEventLoop::ExcludeUserInputEvents);
            }
            watcher.waitForFinished();
            status->clearMessage();
            try {
                auto candidates = watcher.result();
                if (candidates.empty()) {
                    QMessageBox::warning(parent, title, tx(Text::SessionXorpadRecoveryFailed));
                    continue;
                }
                if (candidates.size() == 1) {
                    return Session::ChosenXorpad{std::move(candidates.front().key), true};
                }
                QStringList versions;
                for (const auto& candidate : candidates) {
                    versions.push_back(QString::number(candidate.version));
                }
                bool accepted = false;
                const auto version = QInputDialog::getItem(parent, title, tx(Text::SessionXorpadRecoveredVersion),
                                                           versions, 0, false, &accepted);
                if (accepted) {
                    return Session::ChosenXorpad{std::move(candidates[versions.indexOf(version)].key), true};
                }
            } catch (const std::exception& e) {
                QMessageBox::warning(parent, title,
                                     tx(Text::SessionXorpadRecoveryFailed) + QStringLiteral("\n") + qs(e.what()));
            }
            continue;
        }
        const auto file = selection.source == XorpadSource::Library
                              ? selection.file
                              : QFileDialog::getOpenFileName(parent, title, {}, tx(Text::SessionXorpadFiles));
        if (file.isEmpty()) {
            return std::nullopt;
        }
        try {
            if (auto key = wq::read_bytes(to_path(file)); !key.empty()) {
                session.log(wwiser::LogLevel::Info,
                            tx(Text::SessionXorpadLoadedFrom).arg(QDir::toNativeSeparators(file)));
                if (selection.source == XorpadSource::Library) {
                    settings().setValue(kLastXorpadFolder, selection.folder);
                }
                return Session::ChosenXorpad{std::move(key), false, to_path(file)};
            }
        } catch (const std::exception&) {
            // The picker stays available for choosing another file.
        }
        QMessageBox::warning(parent, title, tx(Text::SessionXorpadNotRead).arg(file));
    }
}

QToolButton* close_button(QDockWidget* dock) {
    auto* close = new QToolButton(dock);
    close->setIcon(icons::get(QStringLiteral("close-small")));
    close->setIconSize(QSize(12, 12));
    close->setFixedSize(18, 18);
    close->setAutoRaise(true);
    localized(close, Text::MainCloseBringItBackFromThe, &QWidget::setToolTip);
    QObject::connect(close, &QToolButton::clicked, dock, &QDockWidget::close);
    return close;
}

// The buttons of the toolbar show only their icons: the tip names the command
// and its keys before what it does.
void bind_button_tip(QAction* action, std::optional<Text> detail = {}) {
    bind_ui_text(action, [action, detail] {
        QString name = action->text();
        name.remove(QLatin1Char('&')).remove(QChar(0x2026));
        const QString keys = action->shortcut().toString(QKeySequence::NativeText);
        const QString head = keys.isEmpty() ? name : QStringLiteral("%1 (%2)").arg(name, keys);
        action->setToolTip(detail ? head + QLatin1Char('\n') + tx(*detail) : head);
    });
}

// A toolbar as long as its buttons. A docked bar comes back with the length
// the saved layout has, which cuts off the buttons added since.
void fit_to_buttons(QToolBar* toolbar) {
    const auto fit = [toolbar](Qt::Orientation orientation) {
        toolbar->setMinimumSize(0, 0);
        const QSize hint = toolbar->sizeHint();
        if (orientation == Qt::Horizontal) {
            toolbar->setMinimumWidth(hint.width());
        } else {
            toolbar->setMinimumHeight(hint.height());
        }
    };
    QObject::connect(toolbar, &QToolBar::orientationChanged, toolbar, fit);
    // once the style sheet has given the buttons their size
    QTimer::singleShot(0, toolbar, [toolbar, fit] { fit(toolbar->orientation()); });
}

bool is_mod_project(const QString& path) {
    return path.endsWith(qs(wq::kModProjectExtension), Qt::CaseInsensitive);
}

// Key presses of the whole application, before the widget with the focus.
class KeyFilter final : public QObject {
public:
    using Handle = std::function<bool(QObject* receiver, const QKeyEvent& key)>;

    KeyFilter(Handle handle, QObject* parent) : QObject(parent), handle_(std::move(handle)) {}

    bool eventFilter(QObject* watched, QEvent* event) override {
        return event->type() == QEvent::KeyPress && handle_(watched, static_cast<const QKeyEvent&>(*event));
    }

private:
    Handle handle_;
};

// Part of the main window: in it, or in one of its docks or toolbars
// floating on their own; not in a dialog.
bool in_window(const QWidget& widget, const QWidget& window) {
    const QWidget* top = widget.window();
    return top == &window || ((qobject_cast<const QDockWidget*>(top) || qobject_cast<const QToolBar*>(top)) &&
                              top->parentWidget() && top->parentWidget()->window() == &window);
}

// A field that takes typed text, where space is a space.
bool takes_text(const QWidget& widget) {
    if (const auto* line = qobject_cast<const QLineEdit*>(&widget)) {
        return !line->isReadOnly();
    }
    if (const auto* text = qobject_cast<const QTextEdit*>(&widget)) {
        return !text->isReadOnly();
    }
    if (const auto* text = qobject_cast<const QPlainTextEdit*>(&widget)) {
        return !text->isReadOnly();
    }
    if (const auto* spin = qobject_cast<const QAbstractSpinBox*>(&widget)) {
        return !spin->isReadOnly();
    }
    const auto* combo = qobject_cast<const QComboBox*>(&widget);
    return combo && combo->isEditable();
}

class VoiceLanguageCombo final : public QComboBox {
public:
    using QComboBox::QComboBox;

    QSize sizeHint() const override {
        QStyleOptionComboBox option;
        initStyleOption(&option);
        auto size = QComboBox::sizeHint();
        const int label_width = fontMetrics().horizontalAdvance(option.currentText) + iconSize().width() + 4;
        size.setWidth(style()->sizeFromContents(QStyle::CT_ComboBox, &option, QSize(label_width, 0), this).width());
        return size;
    }

    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void initStyleOption(QStyleOptionComboBox* option) const override {
        QComboBox::initStyleOption(option);
        option->currentText = tx(Text::MainVoiceLanguageButton).arg(option->currentText);
        option->currentIcon = icon_;
    }

    void wheelEvent(QWheelEvent* event) override { event->ignore(); }

private:
    const QIcon icon_ = icons::get(QStringLiteral("language"));
};

QIcon swatch_icon(const QColor& color) {
    constexpr int kSize = 12;
    constexpr int kScale = 2;
    QPixmap pixmap(kSize * kScale, kSize * kScale);
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(kScale);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor border = color.lightnessF() > 0.55 ? color.darker(135) : color.lighter(135);
    border.setAlpha(180);
    painter.setPen(QPen(border, 1.0));
    painter.setBrush(color);
    painter.drawEllipse(QRectF(1.0, 1.0, kSize - 2.0, kSize - 2.0));
    return QIcon(pixmap);
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setObjectName(QStringLiteral("mainWindow"));
    session_ =
        new Session([this](bool replacing,
                           const Session::RecoverXorpad& recover) {
            return choose_xorpad(this, replacing, recover, *session_);
        },
                    this);
    playback_ = new Playback(*session_, this);
    setWindowTitle(QGuiApplication::applicationDisplayName());
    setAcceptDrops(true);

    create_actions();
    auto* menu_bar = new QMenuBar(this);
    create_toolbar();
    create_voice_toolbar();

    create_docks();
    properties_->set_breadcrumbs_visible(breadcrumbs_visible());
    create_menus(menu_bar);
    install_title_bar(this, menu_bar);
    create_status_bar();

    connect(session_, &Session::message, log_, &LogView::add);
    connect(session_, &Session::files_changed, this, &MainWindow::files_changed);
    connect(session_, &Session::property_structure_changed, this, &MainWindow::property_structure_changed);
    connect(session_, &Session::voice_language_changed, this, &MainWindow::voice_language_changed);
    connect(session_, &Session::content_changed, this, [this] { refresh_content(); });
    connect(session_, &Session::focus, this, &MainWindow::focus);
    connect(session_, &Session::busy_changed, this, &MainWindow::busy_changed);
    // asked after the load is done: the views first show what it opened
    connect(session_, &Session::linked_files_found, this, [this](const wq::LinkedFiles& linked) {
        QTimer::singleShot(0, this, [this, linked] { offer_linked_files(linked); });
    });

    connect(explorer_, &ExplorerView::selected, this, [this](const Target& t) { select(t, Origin::Explorer); });
    connect(events_, &EventsList::selected, this, [this](const Target& t) { select(t, Origin::Events); });
    connect(search_, &SearchView::selected, this, [this](const Target& t) { select(t, Origin::Link); });
    connect(contents_, &ContentsView::selected, this, [this](const Target& t) { select(t, Origin::Contents); });
    connect(contents_, &ContentsView::opened, this, [this](const Target& t) { select(t, Origin::Link); });
    connect(properties_, &PropertyEditor::history_requested, this, &MainWindow::navigate_history);
    connect(properties_, &PropertyEditor::navigate, this, [this](const Target& t) { select(t, Origin::Link); });
    connect(properties_, &PropertyEditor::problems_requested, this, [this] { show_export_dock(ProblemsPage); });
    connect(changes_, &ChangesView::selected, this, [this](const Target& t) { select(t, Origin::Link); });
    const auto play = [this](const Target& t) { player_->play(t); };
    connect(explorer_, &ExplorerView::play_requested, this, play);
    connect(events_, &EventsList::play_requested, this, play);
    connect(search_, &SearchView::play_requested, this, play);
    connect(contents_, &ContentsView::play_requested, this, play);
    connect(properties_, &PropertyEditor::play_requested, this, play);
    connect(properties_, &PropertyEditor::impulse_requested, player_, &Transport::play_impulse);

    // After the title bar: the caption has to be gone before the geometry comes back.
    if (!restoreGeometry(settings().value(kGeometryKey).toByteArray())) {
        resize(1440, 900);
    }
    default_layout();
    const bool restored = restoreState(settings().value(kStateKey).toByteArray(), kLayoutVersion) &&
                          center_->restoreState(settings().value(kCenterStateKey).toByteArray(), kLayoutVersion);
    if (!restored) {
        default_layout();
        // A maximized window only gets its final size when shown.
        QTimer::singleShot(0, this, &MainWindow::resize_default_docks);
    }
    watch_layout();
    qApp->installEventFilter(this);
    files_changed();
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
}

// ---------------------------------------------------------------- menus and bars

void MainWindow::create_actions() {
    open_folder_action_ =
        localized(new QAction(icons::get(QStringLiteral("open")), QString(), this), Text::MainOpenSoundFolder);
    open_folder_action_->setShortcut(QKeySequence::Open);
    bind_button_tip(open_folder_action_, Text::MainOpenSoundFolderTip);
    connect(open_folder_action_, &QAction::triggered, this, QOverload<>::of(&MainWindow::open_sound_folder));

    add_banks_action_ =
        localized(new QAction(icons::get(QStringLiteral("add-file")), QString(), this), Text::MainAddBanks);
    add_banks_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    bind_button_tip(add_banks_action_, Text::MainAddBanksTip);
    connect(add_banks_action_, &QAction::triggered, this, &MainWindow::add_banks);

    add_folders_action_ =
        localized(new QAction(icons::get(QStringLiteral("open-folder")), QString(), this), Text::MainAddFolders);
    add_folders_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_O));
    bind_button_tip(add_folders_action_, Text::MainAddFoldersTip);
    connect(add_folders_action_, &QAction::triggered, this, &MainWindow::add_folders);

    open_mod_project_action_ =
        localized(new QAction(icons::get(QStringLiteral("open")), QString(), this), Text::MainOpenModProject);
    localized(open_mod_project_action_, Text::MainOpenModProjectTip, &QAction::setToolTip);
    connect(open_mod_project_action_, &QAction::triggered, this, &MainWindow::open_mod_project);

    save_action_ = localized(new QAction(icons::get(QStringLiteral("save")), QString(), this), Text::MainSave);
    save_action_->setShortcut(QKeySequence::Save);
    bind_button_tip(save_action_, Text::MainSaveProjectTip);
    connect(save_action_, &QAction::triggered, this, &MainWindow::save);

    save_as_action_ =
        localized(new QAction(icons::get(QStringLiteral("save-as")), QString(), this), Text::MainSaveProjectAs);
    save_as_action_->setShortcut(QKeySequence::SaveAs);
    connect(save_as_action_, &QAction::triggered, this, &MainWindow::save_as);

    close_selected_action_ =
        localized(new QAction(icons::get(QStringLiteral("close")), QString(), this), Text::MainCloseSelected);
    close_selected_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_W));
    localized(close_selected_action_, Text::MainCloseSelectedTip, &QAction::setToolTip);
    connect(close_selected_action_, &QAction::triggered, this, [this] { explorer_->close_selected(); });

    close_all_action_ =
        localized(new QAction(icons::get(QStringLiteral("close-all")), QString(), this), Text::MainCloseAll);
    connect(close_all_action_, &QAction::triggered, this, &MainWindow::close_all);

    extract_action_ =
        localized(new QAction(icons::get(QStringLiteral("extract")), QString(), this), Text::MainExtractSounds);
    extract_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    localized(extract_action_, Text::MainAllSoundsOfTheOpenFiles, &QAction::setToolTip);
    connect(extract_action_, &QAction::triggered, this, [this] { media_actions::extract_everything(this, *session_); });

    export_xorpad_action_ =
        localized(new QAction(icons::get(QStringLiteral("save-as")), QString(), this), Text::MainExportXorpad);
    connect(export_xorpad_action_, &QAction::triggered, this, [this] { media_actions::export_xorpad(this, *session_); });

    dump_action_ = localized(new QAction(icons::get(QStringLiteral("dump")), QString(), this), Text::MainXMLDump);
    localized(dump_action_, Text::MainAllOpenBanksInTheWwiser, &QAction::setToolTip);
    connect(dump_action_, &QAction::triggered, this,
            [this] { media_actions::dump_xml(this, *session_, session_->workspace().roots()); });

    back_action_ =
        localized(new QAction(icons::get(QStringLiteral("chevron-left")), QString(), this), Text::MainNavigateBack);
    back_action_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Left));
    back_action_->setAutoRepeat(false);
    bind_button_tip(back_action_);
    connect(back_action_, &QAction::triggered, this, [this] { navigate_history(-1); });

    forward_action_ =
        localized(new QAction(icons::get(QStringLiteral("chevron-right")), QString(), this), Text::MainNavigateForward);
    forward_action_->setShortcut(QKeySequence(Qt::ALT | Qt::Key_Right));
    forward_action_->setAutoRepeat(false);
    bind_button_tip(forward_action_);
    connect(forward_action_, &QAction::triggered, this, [this] { navigate_history(1); });
    addActions({back_action_, forward_action_});

    undo_action_ = localized(new QAction(icons::get(QStringLiteral("undo")), QString(), this), Text::MainUndo);
    undo_action_->setShortcuts(QKeySequence::Undo);
    bind_button_tip(undo_action_);
    connect(undo_action_, &QAction::triggered, session_, &Session::undo);

    redo_action_ = localized(new QAction(icons::get(QStringLiteral("redo")), QString(), this), Text::MainRedo);
    redo_action_->setShortcuts(QKeySequence::Redo);  // Ctrl+Y, Ctrl+Shift+Z
    bind_button_tip(redo_action_);
    connect(redo_action_, &QAction::triggered, session_, &Session::redo);

    batch_replace_action_ =
        localized(new QAction(icons::get(QStringLiteral("replace")), QString(), this), Text::MainBatchReplace);
    batch_replace_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    localized(batch_replace_action_, Text::MainBatchReplaceTip, &QAction::setToolTip);
    connect(batch_replace_action_, &QAction::triggered, this,
            [this] { media_actions::replace_from_folder(this, *session_); });

    find_action_ =
        localized(new QAction(icons::get(QStringLiteral("search")), QString(), this), Text::MainFindInExplorer);
    find_action_->setShortcut(QKeySequence::Find);
    connect(find_action_, &QAction::triggered, this, &MainWindow::find_in_explorer);

    field_search_action_ =
        localized(new QAction(icons::get(QStringLiteral("search")), QString(), this), Text::MainFieldSearch);
    field_search_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F));
    localized(field_search_action_, Text::MainFieldSearchTip, &QAction::setToolTip);
    connect(field_search_action_, &QAction::triggered, this, &MainWindow::show_field_search);

    converter_action_ =
        localized(new QAction(icons::get(QStringLiteral("encode")), QString(), this), Text::MainSoundConverter);
    localized(converter_action_, Text::MainTheSoundsOfAFolderTo, &QAction::setToolTip);
    connect(converter_action_, &QAction::triggered, this, &MainWindow::show_converter);

    event_search_action_ =
        localized(new QAction(icons::get(QStringLiteral("search")), QString(), this), Text::EventSearchMenu);
    localized(event_search_action_, Text::EventSearchMenuTip, &QAction::setToolTip);
    connect(event_search_action_, &QAction::triggered, this, &MainWindow::show_event_search);

    name_bases_action_ =
        localized(new QAction(icons::get(QStringLiteral("events")), QString(), this), Text::MainNameBases);
    localized(name_bases_action_, Text::MainWqnFilesNamesOfEventsSwitches, &QAction::setToolTip);
    connect(name_bases_action_, &QAction::triggered, this, &MainWindow::show_name_bases);

    xorpad_bases_action_ =
        localized(new QAction(icons::get(QStringLiteral("library")), QString(), this), Text::MainXorpadBases);
    localized(xorpad_bases_action_, Text::MainXorpadBasesTip, &QAction::setToolTip);
    connect(xorpad_bases_action_, &QAction::triggered, this, &MainWindow::show_xorpad_bases);

    xorpad_tool_action_ =
        localized(new QAction(icons::get(QStringLiteral("library")), QString(), this), Text::MainXorpadTool);
    localized(xorpad_tool_action_, Text::MainXorpadToolTip, &QAction::setToolTip);
    connect(xorpad_tool_action_, &QAction::triggered, this, &MainWindow::show_xorpad_tool);

    // They work from anywhere in the window, menus closed or not.
    addActions({open_folder_action_, add_banks_action_, add_folders_action_, save_action_, save_as_action_,
                close_selected_action_, extract_action_, undo_action_, redo_action_, batch_replace_action_,
                find_action_, field_search_action_, back_action_, forward_action_});
}

// File, Edit, View, Tools, Settings, Help.
void MainWindow::create_menus(QMenuBar* menu_bar) {
    create_file_menu(menu_bar);
    create_edit_menu(menu_bar);
    create_view_menu(menu_bar);

    // Tools that work without the open files.
    QMenu* tools_menu = localized(menu_bar->addMenu(QString()), Text::MainTools, &QMenu::setTitle);
    tools_menu->addAction(event_search_action_);
    tools_menu->addAction(converter_action_);
    tools_menu->addAction(xorpad_tool_action_);
    localized(tools_menu->addAction(icons::get(QStringLiteral("dump")), QString(), this,
                                    [this] { show_fnv_dialog(this, *session_); }),
              Text::FnvTitle);
    localized(tools_menu->addAction(icons::get(QStringLiteral("replace")), QString(), this,
                                    [this] { show_version_compare(this); }),
              Text::CompareTitle);

    create_settings_menu(menu_bar);

    QMenu* help_menu = localized(menu_bar->addMenu(QString()), Text::MainHelp, &QMenu::setTitle);
    localized(help_menu->addAction(icons::get(QStringLiteral("info")), QString(), this, [this] { show_about(this); }),
              Text::MainAbout);
    localized(help_menu->addAction(icons::get(QStringLiteral("library")), QString(), qApp, &QApplication::aboutQt),
              Text::MainAboutQt);
}

// Opening: a whole sound folder in place of what is open, or banks and
// folders added to it. Then saving, what is taken out, closing.
void MainWindow::create_file_menu(QMenuBar* menu_bar) {
    QMenu* menu = localized(menu_bar->addMenu(QString()), Text::MainFile, &QMenu::setTitle);
    menu->addAction(open_folder_action_);
    menu->addAction(open_mod_project_action_);
    menu->addSeparator();
    menu->addAction(add_banks_action_);
    menu->addAction(add_folders_action_);
    menu->addSeparator();
    menu->addAction(save_action_);
    menu->addAction(save_as_action_);
    QMenu* export_menu =
        localized(menu->addMenu(icons::get(QStringLiteral("extract")), QString()), Text::MainExport, &QMenu::setTitle);
    export_menu->addAction(extract_action_);
    localized(export_menu->addAction(icons::get(QStringLiteral("extract")), QString(), this,
                                     [this] { project_actions::extract_originals(this, *session_); }),
              Text::ProjectExtractOriginals);
    auto* project = localized(export_menu->addAction(icons::get(QStringLiteral("package")), QString(), this,
                                                     [this] { project_actions::export_project(this, *session_); }),
                              Text::MainExportProject);
    localized(project, Text::MainTheOpenBanksAndPackagesAs, &QAction::setToolTip);
    export_menu->addSeparator();
    export_menu->addAction(export_xorpad_action_);
    export_menu->addAction(dump_action_);
    menu->addSeparator();
    menu->addAction(close_selected_action_);
    menu->addAction(close_all_action_);
    menu->addSeparator();
    localized(menu->addAction(icons::get(QStringLiteral("exit")), QString(), this, &QWidget::close), Text::MainExit);
}

// Changes to the open files.
void MainWindow::create_edit_menu(QMenuBar* menu_bar) {
    QMenu* menu = localized(menu_bar->addMenu(QString()), Text::MainEdit, &QMenu::setTitle);
    menu->addAction(undo_action_);
    menu->addAction(redo_action_);
    menu->addSeparator();
    menu->addAction(batch_replace_action_);
    menu->addSeparator();
    menu->addAction(find_action_);
    menu->addAction(field_search_action_);
}

void MainWindow::create_voice_toolbar() {
    voice_toolbar_ = localized(new QToolBar(this), Text::MainVoiceToolbar, &QWidget::setWindowTitle);
    voice_toolbar_->setObjectName(QStringLiteral("voiceToolBar"));
    voice_toolbar_->setIconSize(toolbar_->iconSize());
    voice_picker_ = new VoiceLanguageCombo(voice_toolbar_);
    voice_picker_->setIconSize(voice_toolbar_->iconSize());
    voice_picker_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    localized(voice_picker_, Text::MainVoiceLanguageTip, &QWidget::setToolTip);
    localized(voice_picker_, Text::MainVoiceToolbar, &QWidget::setAccessibleName);
    connect(voice_picker_, &QComboBox::textActivated, this, [this](const QString& name) {
        session_->set_voice_language(name);
        voice_picker_->setCurrentText(session_->voice_language());
    });
    voice_toolbar_->addWidget(voice_picker_);
    addToolBar(Qt::TopToolBarArea, voice_toolbar_);
}

void MainWindow::update_voice_language() {
    voice_picker_->hidePopup();
    voice_picker_->clear();
    for (const auto& language : session_->workspace().voice_languages()) {
        voice_picker_->addItem(qs(language.name));
    }
    const bool has_languages = voice_picker_->count() > 0;
    if (has_languages) {
        voice_picker_->setCurrentText(session_->voice_language());
    } else {
        voice_picker_->addItem(QStringLiteral("\u2014"));
    }
    voice_picker_->setMaxVisibleItems(voice_picker_->count());
    voice_picker_->setEnabled(has_languages);
}

void MainWindow::create_view_menu(QMenuBar* menu_bar) {
    QMenu* menu = localized(menu_bar->addMenu(QString()), Text::MainView, &QMenu::setTitle);
    populate_view_menu(*menu);
    int number = Qt::Key_1;
    for (auto* action : menu->actions()) {
        if (action->isSeparator()) {
            continue;
        }
        action->setShortcut(QKeySequence(QKeyCombination(Qt::ControlModifier, static_cast<Qt::Key>(number++))));
        addAction(action);
    }
    menu->addSeparator();
    localized(menu->addAction(icons::get(QStringLiteral("fit")), QString(), this, &MainWindow::default_layout),
              Text::MainDefaultLayout);
    menu->addSeparator();
    menu->addActions({back_action_, forward_action_});
}

QMenu* MainWindow::createPopupMenu() {
    auto* menu = new QMenu(this);
    populate_view_menu(*menu);
    return menu;
}

void MainWindow::populate_view_menu(QMenu& menu) const {
    for (auto* dock :
         {explorer_dock_, events_dock_, search_dock_, properties_dock_, contents_dock_, export_dock_, player_dock_}) {
        menu.addAction(dock->toggleViewAction());
    }
    menu.addSeparator();
    menu.addActions({toolbar_->toggleViewAction(), voice_toolbar_->toggleViewAction()});
}

void MainWindow::create_settings_menu(QMenuBar* menu_bar) {
    QMenu* menu = localized(menu_bar->addMenu(QString()), Text::MainSettings, &QMenu::setTitle);
    localized(menu->addAction(icons::get(QStringLiteral("settings")), QString(), this, &MainWindow::show_preferences),
              Text::MainPreferences);
    menu->addSeparator();
    menu->addAction(name_bases_action_);
    menu->addAction(xorpad_bases_action_);
}

void MainWindow::show_preferences() {
    QDialog dialog(this);
    localized(&dialog, Text::MainPreferences, &QWidget::setWindowTitle);
    dialog.setWindowIcon(icons::get(QStringLiteral("settings")));
    auto* layout = new QVBoxLayout(&dialog);
    auto* appearance = new QFormLayout;
    auto* themes = new QComboBox(&dialog);
    add_localized_item(*themes, Text::MainSystem, QString());
    add_localized_item(*themes, Text::MainDark, QStringLiteral("dark"));
    add_localized_item(*themes, Text::MainLight, QStringLiteral("light"));
    themes->setCurrentIndex(qMax(0, themes->findData(theme())));
    add_localized_row(*appearance, Text::MainTheme, themes);
    auto* accents = new QComboBox(&dialog);
    accents->setIconSize(QSize(12, 12));
    add_localized_item(*accents, Text::MainSystem, QString());
    add_localized_item(*accents, Text::PreferencesAccentIris, QStringLiteral("iris"));
    add_localized_item(*accents, Text::PreferencesAccentMint, QStringLiteral("mint"));
    add_localized_item(*accents, Text::PreferencesAccentCoral, QStringLiteral("coral"));
    add_localized_item(*accents, Text::PreferencesAccentBlue, QStringLiteral("blue"));
    accents->setCurrentIndex(qMax(0, accents->findData(accent())));
    const auto update_accent_icons = [themes, accents] {
        const auto selected_theme = themes->currentData().toString();
        const bool preview_dark = selected_theme == QLatin1StringView("dark") ||
                                  (selected_theme != QLatin1StringView("light") &&
                                   QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
        for (int i = 0; i < accents->count(); ++i) {
            accents->setItemIcon(i, swatch_icon(accent_color(accents->itemData(i).toString(), preview_dark)));
        }
    };
    update_accent_icons();
    connect(themes, &QComboBox::currentIndexChanged, &dialog, update_accent_icons);
    add_localized_row(*appearance, Text::PreferencesAccent, accents);
    auto* languages = new QComboBox(&dialog);
    add_localized_item(*languages, Text::MainSystem, QString());
    for (const Language item : wq::i18n::kLanguages) {
        languages->addItem(qs(wq::i18n::native_name(item)), qs(wq::i18n::code(item)));
    }
    languages->setCurrentIndex(qMax(0, languages->findData(language())));
    add_localized_row(*appearance, Text::MainLanguage, languages);
    layout->addLayout(appearance);
    auto* navigation = localized(new QGroupBox(&dialog), Text::PreferencesNavigation, &QGroupBox::setTitle);
    auto* options = new QVBoxLayout(navigation);
    auto* breadcrumbs = localized(new QCheckBox(navigation), Text::PreferencesBreadcrumbs);
    breadcrumbs->setChecked(breadcrumbs_visible());
    options->addWidget(breadcrumbs);
    layout->addWidget(navigation);
    auto* player_group = localized(new QGroupBox(&dialog), Text::MainPlayer, &QGroupBox::setTitle);
    auto* player_form = new QFormLayout(player_group);
    auto* visuals = new QComboBox(player_group);
    add_localized_item(*visuals, Text::TransportVisualWave, static_cast<int>(VisualMode::Wave));
    add_localized_item(*visuals, Text::TransportVisualSpectrum, static_cast<int>(VisualMode::Spectrum));
    add_localized_item(*visuals, Text::TransportVisualEnvelope, static_cast<int>(VisualMode::Envelope));
    visuals->setCurrentIndex(qMax(0, visuals->findData(static_cast<int>(visual_mode()))));
    add_localized_row(*player_form, Text::PreferencesVisualMode, visuals);
    layout->addWidget(player_group);
    layout->addStretch();
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Apply | QDialogButtonBox::Cancel, &dialog);

    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.resize(440, 315);
    connect(buttons->button(QDialogButtonBox::Apply), &QPushButton::clicked, &dialog,
            [this, breadcrumbs, themes, accents, visuals, languages] {
                const bool show_breadcrumbs = breadcrumbs->isChecked();
                if (show_breadcrumbs != breadcrumbs_visible()) {
                    settings().setValue(kBreadcrumbsKey, show_breadcrumbs);
                    settings().sync();
                    properties_->set_breadcrumbs_visible(show_breadcrumbs);
                }
                const auto selected_theme = themes->currentData().toString();
                if (selected_theme != theme()) {
                    set_theme(selected_theme);
                }
                const auto selected_accent = accents->currentData().toString();
                if (selected_accent != accent()) {
                    set_accent(selected_accent);
                }
                const auto selected_visual = static_cast<VisualMode>(visuals->currentData().toInt());
                if (selected_visual != visual_mode()) {
                    player_->set_visual_mode(selected_visual);
                }
                change_language(languages->currentData().toString());
            });
    dialog.exec();
}

void MainWindow::change_language(const QString& code) {
    const QScopedValueRollback guard(selecting_, true);
    if (!set_language(code)) {
        return;
    }
    refresh_content(true);
    update();
    contents_->update_title();
    update_busy();
    update_problems();
    update_voice_language();
}

// One window at a time; it stays open beside the main one.
void MainWindow::show_converter() {
    if (!converter_) {
        converter_ = new SoundConverter(this);
    }
    converter_->show();
    converter_->raise();
    converter_->activateWindow();
}

// The folder the open files came from, else the game folder opened last.
void MainWindow::show_event_search() {
    QString folder;
    const auto& workspace = session_->workspace();
    if (!workspace.empty()) {
        const auto& input = !workspace.banks().empty()      ? workspace.banks().front().input
                            : !workspace.packages().empty() ? workspace.packages().front().input
                                                            : workspace.media_files().front().input;
        folder = qs(input.in_folder ? input.base : input.file.parent_path());
    } else {
        folder = last_folder(kSoundFolder);
    }
    if (!event_search_) {
        event_search_ = new EventSearchDialog(*session_, folder, this);
    } else {
        event_search_->set_folder(folder);
    }
    event_search_->show();
    event_search_->raise();
    event_search_->activateWindow();
}

void MainWindow::show_name_bases() {
    if (!name_bases_) {
        name_bases_ = new NameBasesDialog(*session_, this);
        connect(name_bases_, &NameBasesDialog::bases_changed, contents_, &ContentsView::update_recent);
    }
    name_bases_->show();
    name_bases_->raise();
    name_bases_->activateWindow();
}

void MainWindow::show_xorpad_bases() {
    if (!xorpad_bases_) {
        xorpad_bases_ = new XorpadBasesDialog(*session_, this);
    }
    xorpad_bases_->show();
    xorpad_bases_->raise();
    xorpad_bases_->activateWindow();
}

void MainWindow::show_xorpad_tool() {
    if (!xorpad_tool_) {
        xorpad_tool_ = new XorpadToolDialog(*session_, this);
    }
    xorpad_tool_->show();
    xorpad_tool_->raise();
    xorpad_tool_->activateWindow();
}

// Icons only; it is dragged to any side of the window or out of it.
void MainWindow::create_toolbar() {
    toolbar_ = localized(new QToolBar(this), Text::MainToolbar, &QWidget::setWindowTitle);
    toolbar_->setObjectName(QStringLiteral("mainToolBar"));
    toolbar_->setIconSize(QSize(18, 18));
    toolbar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar_->addAction(open_folder_action_);
    toolbar_->addSeparator();
    toolbar_->addAction(add_banks_action_);
    toolbar_->addAction(add_folders_action_);
    toolbar_->addSeparator();
    toolbar_->addAction(save_action_);
    toolbar_->addSeparator();
    toolbar_->addAction(undo_action_);
    toolbar_->addAction(redo_action_);
    // drawn by the style sheet: the native frame of a hovered button sticks
    // out of the bar's rounded border
    for (auto* action :
         {open_folder_action_, add_banks_action_, add_folders_action_, save_action_, undo_action_, redo_action_}) {
        toolbar_->widgetForAction(action)->setObjectName(QStringLiteral("barButton"));
    }
    addToolBar(Qt::TopToolBarArea, toolbar_);
    fit_to_buttons(toolbar_);
}

void MainWindow::create_status_bar() {
    auto* bar = statusBar();
    status_ = new QLabel(bar);
    status_->setContentsMargins(4, 0, 6, 0);
    bar->addWidget(status_, 1);

    busy_label_ = new QLabel(tx(Text::MainLoading), bar);
    busy_label_->hide();
    bar->addPermanentWidget(busy_label_);
    busy_bar_ = new BusyBar(bar);
    busy_bar_->hide();
    bar->addPermanentWidget(busy_bar_);
    mixing_delay_ = new QTimer(this);
    mixing_delay_->setSingleShot(true);
    mixing_delay_->setInterval(kMixingDelayMs);
    connect(mixing_delay_, &QTimer::timeout, this, &MainWindow::update_busy);
    connect(player_, &Transport::working_changed, this, [this](bool working) {
        if (working) {
            mixing_delay_->start();
        } else {
            mixing_delay_->stop();
            update_busy();
        }
    });
    coverage_ = new QLabel(bar);
    localized(coverage_, Text::MainHowManyObjectsHaveNamesFiles, &QWidget::setToolTip);
    bar->addPermanentWidget(coverage_);
    xorpad_label_ = localized(new QLabel(bar), Text::SessionXorpadLoaded);
    xorpad_label_->hide();
    bar->addPermanentWidget(xorpad_label_);

    problems_ = new QToolButton(bar);
    problems_->setAutoRaise(true);
    problems_->setIcon(icons::get(QStringLiteral("log")));
    problems_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    localized(problems_, Text::MainOpenProblems, &QWidget::setToolTip);
    bar->addPermanentWidget(problems_);
    update_problems();
    connect(session_, &Session::load_problems_changed, this, &MainWindow::update_problems);
    connect(problems_, &QToolButton::clicked, this, [this] { show_export_dock(ProblemsPage); });
}

void MainWindow::update_problems() {
    const auto count = session_->load_problems().size();
    const QString count_text = tx(Text::MainProblemsCount).arg(count);
    problems_->setText(count_text);
    problems_->setStyleSheet(QStringLiteral("color: %1;").arg(colors::modified().name()));
    problems_->setVisible(count > 0);
    export_tabs_->setTabText(ProblemsPage, count == 0 ? tx(Text::MainProblems) : count_text);
    export_tabs_->setTabTextColor(ProblemsPage, count == 0 ? QColor() : colors::modified());
}

// ---------------------------------------------------------------- widgets

QDockWidget* MainWindow::add_dock(QMainWindow* host, const QString& name, Text title, const QString& icon,
                                  QWidget* content, QList<QWidget*> title_widgets) {
    auto* dock = localized(new CardDock(host), title, &QWidget::setWindowTitle);
    dock->setObjectName(name);
    dock->setWindowIcon(icons::get(icon));
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                      QDockWidget::DockWidgetFloatable);
    if (title_widgets.empty()) {
        auto* label = card_title(tx(title), dock);
        connect(dock, &QDockWidget::windowTitleChanged, label, &QLabel::setText);
        title_widgets = {label, nullptr};
    }
    title_widgets.append(close_button(dock));
    dock->setTitleBarWidget(card_head(title_widgets, dock));
    dock->setWidget(card_body(content, dock));
    return dock;
}

// The object name "notes" is the key of the Export panel in the saved layout.
QDockWidget* MainWindow::add_export_dock() {
    auto* content = new QWidget(this);
    export_tabs_ = new QTabBar(content);
    export_tabs_->setDrawBase(false);
    export_tabs_->setExpanding(false);
    auto* pages = new QStackedWidget(content);
    const auto add_page = [this, pages](QWidget* page, Text label, const QIcon& icon) {
        pages->addWidget(page);
        const int index = export_tabs_->addTab(icon, tx(label));
        bind_ui_text(export_tabs_, [this, index, label] { export_tabs_->setTabText(index, tx(label)); });
    };
    add_page(changes_, Text::MainChangesTab, icons::get(QStringLiteral("changes")));
    add_page(load_problems_, Text::MainProblems, {});
    add_page(log_, Text::MainLog, icons::get(QStringLiteral("log")));

    auto* layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(export_tabs_);
    layout->addWidget(pages, 1);
    connect(export_tabs_, &QTabBar::currentChanged, pages, &QStackedWidget::setCurrentIndex);
    return add_dock(this, QStringLiteral("notes"), Text::MainExportDock, QStringLiteral("changes"), content);
}

void MainWindow::show_export_dock(int page) {
    export_dock_->show();
    export_dock_->raise();
    export_tabs_->setCurrentIndex(page);
}

void MainWindow::create_docks() {
    explorer_ = new ExplorerView(*session_, this);
    events_ = new EventsList(*session_, this);
    search_ = new SearchView(*session_, this);
    properties_ = new PropertyEditor(*session_, {open_folder_action_, add_banks_action_, add_folders_action_}, this);
    contents_ = new ContentsView(*session_, this);
    connect(contents_, &ContentsView::recent_requested, this, &MainWindow::open_recent);
    connect(contents_, &ContentsView::name_bases_requested, this, &MainWindow::show_name_bases);
    connect(contents_, &ContentsView::name_bases_changed, this, [this] {
        if (name_bases_) {
            name_bases_->refresh();
        }
    });
    changes_ = new ChangesView(*session_, this);
    log_ = new LogView(this);
    load_problems_ = new ProblemsView(*session_, this);
    player_ = new Transport(*session_, *playback_, this);
    qApp->installEventFilter(
        new KeyFilter([this](QObject* receiver, const QKeyEvent& key) { return space_plays(receiver, key); }, this));

    center_ = new CenterWorkspace(this, {open_folder_action_, add_banks_action_, add_folders_action_});
    setCentralWidget(center_);
    center_->show();

    explorer_dock_ = add_dock(this, QStringLiteral("explorer"), Text::MainExplorer, QStringLiteral("tree"), explorer_);
    events_dock_ = add_dock(this, QStringLiteral("events"), Text::CommonEvents, QStringLiteral("events"), events_);
    search_dock_ = add_dock(this, QStringLiteral("search"), Text::SearchTitle, QStringLiteral("search"), search_);
    properties_dock_ =
        add_dock(center_, QStringLiteral("properties"), Text::MainPropertyEditor, QStringLiteral("object"), properties_,
                 properties_->title_widgets(back_action_, forward_action_));
    contents_dock_ = add_dock(center_, QStringLiteral("contents"), Text::ContentsContents, QStringLiteral("folder"),
                              contents_, contents_->title_widgets());
    export_dock_ = add_export_dock();
    // "transport": the key of the saved layout
    player_dock_ = add_dock(this, QStringLiteral("transport"), Text::MainPlayer, QStringLiteral("play"), player_);

    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::South);
    setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::TopRightCorner, Qt::RightDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
}

// The size of the window and the widgets' places and sizes are kept as they
// change, not only on exit: a crash or a killed process keeps them too.
void MainWindow::watch_layout() {
    layout_timer_ = new QTimer(this);
    layout_timer_->setSingleShot(true);
    layout_timer_->setInterval(500);
    connect(layout_timer_, &QTimer::timeout, this, &MainWindow::save_layout);
    const auto changed = [this] {
        layout_timer_->start();
        update();
        if (center_) {
            center_->update();
        }
    };
    for (auto* host : {static_cast<QMainWindow*>(this), center_}) {
        for (auto* dock : host->findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
            // Floating dock geometry is watched by the application event filter.
            connect(dock, &QDockWidget::dockLocationChanged, this, changed);
            connect(dock, &QDockWidget::topLevelChanged, this, changed);
            connect(dock, &QDockWidget::visibilityChanged, this, changed);
        }
    }
    for (auto* toolbar : {toolbar_, voice_toolbar_}) {
        connect(toolbar, &QToolBar::topLevelChanged, this, changed);
        connect(toolbar, &QToolBar::orientationChanged, this, changed);
        connect(toolbar, &QToolBar::visibilityChanged, this, changed);
    }
}

void MainWindow::save_layout() {
    if (!isVisible()) {
        return;  // closing: kept by closeEvent while still shown
    }
    settings().setValue(kGeometryKey, saveGeometry());
    settings().setValue(kStateKey, saveState(kLayoutVersion));
    settings().setValue(kCenterStateKey, center_->saveState(kLayoutVersion));
}

void MainWindow::default_layout() {
    const auto outer_docks = findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly);
    const auto center_docks = center_->findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly);
    for (auto* dock : outer_docks) {
        dock->setFloating(false);
        removeDockWidget(dock);
    }
    for (auto* dock : center_docks) {
        dock->setFloating(false);
        center_->removeDockWidget(dock);
    }
    for (auto* toolbar : {toolbar_, voice_toolbar_}) {
        removeToolBar(toolbar);  // docked again if it floats
        addToolBar(Qt::TopToolBarArea, toolbar);
        toolbar->show();
    }
    addDockWidget(Qt::LeftDockWidgetArea, explorer_dock_);
    splitDockWidget(explorer_dock_, events_dock_, Qt::Vertical);
    tabifyDockWidget(events_dock_, search_dock_);
    addDockWidget(Qt::RightDockWidgetArea, export_dock_);
    splitDockWidget(export_dock_, player_dock_, Qt::Vertical);
    center_->addDockWidget(Qt::LeftDockWidgetArea, properties_dock_);
    center_->splitDockWidget(properties_dock_, contents_dock_, Qt::Vertical);
    for (auto* dock : outer_docks) {
        dock->show();
    }
    for (auto* dock : center_docks) {
        dock->show();
    }
    events_dock_->raise();
    export_tabs_->setCurrentIndex(ChangesPage);
    resize_default_docks();
}

void MainWindow::resize_default_docks() {
    // The requested proportions are limited by the minimum size of each dock.
    const int width = contentsRect().width();
    const int height = contentsRect().height();
    resizeDocks({explorer_dock_}, {width * 19 / 100}, Qt::Horizontal);
    resizeDocks({export_dock_}, {width * 29 / 100}, Qt::Horizontal);
    resizeDocks({explorer_dock_, events_dock_}, {height * 56 / 100, height * 44 / 100}, Qt::Vertical);
    center_->resizeDocks({properties_dock_, contents_dock_}, {height * 52 / 100, height * 48 / 100}, Qt::Vertical);
    resizeDocks({export_dock_, player_dock_}, {height * 52 / 100, height * 48 / 100}, Qt::Vertical);
}

// ---------------------------------------------------------------- selection

// A view that chooses a row of its own while the others are filled or the
// Property Editor switches its pages (a list given the focus takes its first
// row) selects nothing.
void MainWindow::select(const Target& target, Origin origin) {
    if (selecting_ || properties_->switching()) {
        return;
    }
    const QScopedValueRollback guard(selecting_, true);
    selection_origin_ = origin;
    properties_->show_target(target);
    if (origin != Origin::Contents) {
        if (target.kind != Target::Kind::Media && target.kind != Target::Kind::PackageEntry) {
            contents_origin_ = origin;
            contents_event_ = origin == Origin::Events ? target.object : nullptr;
        }
        contents_->show_target(target);
    }
    player_->choose(target);
    if (origin == Origin::Link && target.kind == Target::Kind::Object) {
        explorer_->reveal(target);
    }
    remember_navigation(target);
}

void MainWindow::remember_navigation(const Target& target) {
    if (target.kind == Target::Kind::None && session_->workspace().empty()) {
        return;
    }
    const NavigationEntry entry{target,           contents_->target(), selection_origin_,
                                contents_origin_, contents_event_,     properties_->navigation_title()};
    if (!navigation_.empty() && navigation_[navigation_index_] == entry) {
        navigation_[navigation_index_].title = entry.title;
        return;
    }
    if (!navigation_.empty()) {
        navigation_.resize(navigation_index_ + 1);
    }
    navigation_.push_back(entry);
    constexpr std::size_t limit = 200;
    if (navigation_.size() > limit) {
        navigation_.erase(navigation_.begin());
    }
    navigation_index_ = navigation_.size() - 1;
    update_navigation_actions();
}

void MainWindow::navigate_history(int step) {
    const auto index = static_cast<std::int64_t>(navigation_index_) + step;
    if (selecting_ || properties_->switching() || session_->busy() || step == 0 || index < 0 ||
        index >= static_cast<std::int64_t>(navigation_.size())) {
        return;
    }
    const QScopedValueRollback guard(selecting_, true);
    navigation_index_ = static_cast<std::size_t>(index);
    const auto& entry = navigation_[navigation_index_];
    if (contents_->target() != entry.contents) {
        contents_->show_target(entry.contents);
    }
    contents_origin_ = entry.contents_origin;
    contents_event_ = entry.contents_event;
    selection_origin_ = entry.origin;
    properties_->show_target(entry.target);
    player_->choose(entry.target);
    if (entry.target.kind == Target::Kind::None) {
        explorer_->clear_selection();
        events_->clear_selection();
    } else {
        switch (entry.origin) {
            case Origin::Explorer: explorer_->reveal(entry.target); break;
            case Origin::Contents: contents_->reveal(entry.target); break;
            case Origin::Events: events_->reveal(*entry.target.object); break;
            case Origin::Link:
                if (entry.target.kind == Target::Kind::Object) {
                    explorer_->reveal(entry.target);
                }
                break;
        }
    }
    update_navigation_actions();
}

void MainWindow::update_navigation_actions() {
    const bool ready = !session_->busy() && !navigation_.empty();
    back_action_->setEnabled(ready && navigation_index_ > 0);
    forward_action_->setEnabled(ready && navigation_index_ + 1 < navigation_.size());
    QStringList titles;
    if (!navigation_.empty()) {
        titles.reserve(static_cast<qsizetype>(navigation_index_));
        for (std::size_t i = 0; i < navigation_index_; ++i) {
            titles.push_back(navigation_[i].target.kind == Target::Kind::None ? tx(Text::WelcomeSession)
                                                                              : navigation_[i].title);
        }
    }
    properties_->set_breadcrumbs(std::move(titles), ready);
}

// ---------------------------------------------------------------- files

// From the command line (a file association) or dropped on the window:
// banks, packages, .wem and folders are added to what is open; a mod project
// opens in place of it, the first one if there are several.
void MainWindow::open(const QStringList& paths) {
    QStringList files;
    QString mod_project;
    for (const QString& path : paths) {
        if (path.isEmpty()) {
            continue;
        }
        if (is_mod_project(path)) {
            if (mod_project.isEmpty()) {
                mod_project = path;
            }
        } else {
            files << QFileInfo(path).absoluteFilePath();
        }
    }
    if (!mod_project.isEmpty()) {
        open_mod_project_file(mod_project);
    }
    if (!files.isEmpty()) {
        session_->open(files);
    }
}

// The game's or a mod's sound folder in place of what is open.
void MainWindow::open_sound_folder() {
    const QString folder = choose_folder(this, tx(Text::MainOpenSoundFolderTitle), last_folder(kSoundFolder));
    open_sound_folder(folder);
}

void MainWindow::open_sound_folder(const QString& folder) {
    if (folder.isEmpty() || session_->busy() || !close_all()) {
        return;
    }
    remember_folder(kSoundFolder, folder);
    session_->open_project(folder);
    opening_project_ = session_->busy();
}

void MainWindow::open_recent(const QString& path) {
    if (session_->busy()) {
        return;
    }
    const QFileInfo info(path);
    if (!info.exists()) {
        forget_recent_path(path);
        contents_->update_recent();
        QMessageBox message(QMessageBox::Information, tx(Text::WelcomeRecent),
                            tx(Text::WelcomeMissingPath).arg(QDir::toNativeSeparators(path)), QMessageBox::Ok, this);
        message.setTextFormat(Qt::PlainText);
        message.exec();
        return;
    }
    if (info.isDir()) {
        open_sound_folder(path);
    } else {
        open_mod_project_file(path);
    }
}

void MainWindow::remember_current_project() {
    if (session_->busy() || session_->workspace().empty()) {
        return;
    }
    const auto& project = session_->mod_project_file();
    const auto& folder = session_->project_folder();
    if (!project.empty() || !folder.empty()) {
        remember_recent_path(qs(project.empty() ? folder : project));
        contents_->update_recent();
    }
}

void MainWindow::add_banks() {
    const QStringList paths = choose_files(this, tx(Text::MainAddBanksTitle), last_folder(kOpenFolder));
    if (!paths.isEmpty()) {
        remember_folder(kOpenFolder, paths.front());
        open(paths);
    }
}

void MainWindow::add_folders() {
    const QStringList folders = choose_folders(this, tx(Text::MainAddFoldersTitle), last_folder(kOpenFolder));
    if (!folders.isEmpty()) {
        // The next window starts beside them, not inside the first one.
        remember_folder(kOpenFolder, QFileInfo(folders.front()).absolutePath());
        open(folders);
    }
}

bool MainWindow::may_drop_edits(Text title, Text question) {
    return !session_->has_unsaved_edits() || QMessageBox::question(this, tx(title), tx(question)) == QMessageBox::Yes;
}

// False if the files stay open: the unsaved changes are kept, or a load runs.
bool MainWindow::close_all() {
    if (!may_drop_edits(Text::MainCloseAllTool, Text::MainThereAreUnsavedChangesCloseWithout)) {
        return false;
    }
    session_->close_all();
    return !session_->busy();
}

void MainWindow::open_mod_project() {
    const QString file = QFileDialog::getOpenFileName(this, tx(Text::MainOpenModProjectTitle),
                                                      last_folder(kModProjectFolder), tx(Text::MainModProjects));
    if (!file.isEmpty()) {
        open_mod_project_file(file);
    }
}

void MainWindow::open_mod_project_file(const QString& file) {
    if (!may_drop_edits(Text::MainCloseAllTool, Text::MainThereAreUnsavedChangesCloseWithout)) {
        return;
    }
    const bool was_busy = session_->busy();
    remember_folder(kModProjectFolder, QFileInfo(file).absolutePath());
    session_->open_mod_project(file);
    if (!was_busy) {
        opening_project_ = session_->busy();
    }
}

void MainWindow::find_in_explorer() {
    explorer_dock_->show();
    explorer_dock_->raise();
    explorer_->focus_filter();
}

void MainWindow::show_field_search() {
    search_dock_->show();
    search_dock_->raise();
    search_->focus_search();
}

// Into the project's file; the first time, as save_as.
void MainWindow::save() {
    const auto& file = session_->mod_project_file();
    if (file.empty()) {
        save_as();
        return;
    }
    save_project_file(qs(file));
}

void MainWindow::save_as() {
    const auto& current = session_->mod_project_file();
    const QString start = current.empty() ? last_folder(kModProjectFolder) : qs(current);
    QString file =
        QFileDialog::getSaveFileName(this, tx(Text::MainSaveProjectAsTitle), start, tx(Text::MainModProjects));
    if (file.isEmpty()) {
        return;
    }
    if (!file.endsWith(qs(wq::kModProjectExtension), Qt::CaseInsensitive)) {
        file += qs(wq::kModProjectExtension);
    }
    remember_folder(kModProjectFolder, QFileInfo(file).absolutePath());
    save_project_file(file);
}

void MainWindow::save_project_file(const QString& file) {
    if (!session_->save_mod_project(file, changes_->export_options())) {
        remember_current_project();
    }
}

void MainWindow::property_structure_changed(const BankReparse& banks) {
    const QScopedValueRollback guard(selecting_, true);
    for (auto& entry : navigation_) {
        banks.rebind(entry.target);
        banks.rebind(entry.contents);
        entry.contents_event = banks.object(entry.contents_event);
    }
    contents_event_ = banks.object(contents_event_);
    explorer_->rebind(banks);
    events_->rebind(banks);
    contents_->rebind(banks);
    properties_->rebind(banks);
    player_->refresh_properties(banks);
    refresh_content();
}

void MainWindow::files_changed() {
    navigation_.clear();
    navigation_index_ = 0;
    const QScopedValueRollback guard(selecting_, true);
    selection_origin_ = Origin::Explorer;
    contents_origin_ = Origin::Explorer;
    contents_event_ = nullptr;
    explorer_->rebuild();
    events_->rebuild();
    search_->rebuild();
    contents_->rebuild();
    properties_->rebuild();
    player_->rebuild();
    changes_->refresh();
    update_title();
    update_status();
    remember_navigation(properties_->target());
    update_actions();
    update_voice_language();
}

void MainWindow::voice_language_changed() {
    navigation_.clear();
    navigation_index_ = 0;
    const QScopedValueRollback guard(selecting_, true);
    const auto* old_event = contents_origin_ == Origin::Events ? contents_event_ : nullptr;
    explorer_->refresh_language();
    events_->refresh_language();
    search_->rebuild();
    const auto* new_event = old_event ? events_->updated_event(old_event) : nullptr;
    if (new_event && new_event != old_event && object_id(*new_event) == object_id(*old_event)) {
        const auto target = Target::of_object(*new_event);
        contents_event_ = new_event;
        contents_->show_target(target);
        if (selection_origin_ == Origin::Events || selection_origin_ == Origin::Contents) {
            properties_->show_target(target);
            player_->rebuild(new_event);
            selection_origin_ = Origin::Events;
        } else {
            properties_->refresh();
            player_->rebuild();
        }
    } else {
        contents_->refresh_language();
        properties_->refresh();
        player_->rebuild();
    }
    changes_->refresh();
    update_status();
    update_actions();
    update_voice_language();
    if (!session_->workspace().empty() && properties_->target().kind != Target::Kind::None) {
        navigation_.push_back(
            {Target{}, Target{}, Origin::Explorer, Origin::Explorer, nullptr, tx(Text::WelcomeSession)});
    }
    remember_navigation(properties_->target());
}

// After a structure edit: the object (in its new tree) shown everywhere.
void MainWindow::focus(std::int64_t id) {
    if (const auto* object = session_->workspace().hierarchy().object(id)) {
        select(Target::of_object(*object), Origin::Link);
    }
}

void MainWindow::refresh_content(bool language_changed) {
    const QScopedValueRollback guard(selecting_, true);
    if (language_changed) {
        explorer_->refresh_language();
        events_->refresh_language();
    } else {
        explorer_->refresh();
        events_->refresh();
    }
    search_->refresh();
    contents_->refresh();
    properties_->refresh();
    changes_->refresh();
    update_title();
    update_status();
    update_actions();
}

void MainWindow::busy_changed(bool busy) {
    if (!busy && opening_project_) {
        opening_project_ = false;
        remember_current_project();
    }
    update_busy();
    update_status();
    update_actions();
}

// Work in the background, at the right of the status bar: the files loading,
// or a sound of the preview being mixed once it takes a while.
void MainWindow::update_busy() {
    const bool loading = session_->busy();
    const bool mixing = player_->working() && !mixing_delay_->isActive();
    busy_label_->setText(tx(loading ? Text::MainLoading : Text::MainMixingTheSound));
    busy_label_->setVisible(loading || mixing);
    busy_bar_->setVisible(loading || mixing);
}

// The packages and loose .wem next to new banks that hold their streamed .wem.
void MainWindow::offer_linked_files(const wq::LinkedFiles& linked) {
    constexpr std::size_t kListedPackages = 8;
    QStringList lines;
    for (std::size_t i = 0; i < std::min(linked.packages.size(), kListedPackages); ++i) {
        lines += QStringLiteral("• ") + qs(linked.packages[i].file.filename());
    }
    if (linked.packages.size() > kListedPackages) {
        lines += QStringLiteral("• ") + tx(Text::SessionLinkedMore).arg(linked.packages.size() - kListedPackages);
    }
    if (!linked.media.empty()) {
        lines += QStringLiteral("• ") + tx(Text::SessionLinkedLooseWem).arg(linked.media.size());
    }
    QMessageBox box(QMessageBox::Question, tx(Text::SessionLinkedTitle),
                    tx(Text::SessionLinkedFound).arg(linked.missing).arg(linked.found) + QStringLiteral("\n\n") +
                        lines.join(QLatin1Char('\n')),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(tx(Text::SessionLinkedQuestion));
    box.button(QMessageBox::Yes)->setText(tx(Text::SessionLinkedOpen));
    box.button(QMessageBox::No)->setText(tx(Text::SessionLinkedSkip));
    box.setDefaultButton(QMessageBox::Yes);
    if (box.exec() == QMessageBox::Yes) {
        session_->open_linked(linked);
    }
}

// What can't run while files load, or has nothing to work on.
void MainWindow::update_actions() {
    const bool busy = session_->busy();
    for (auto* action : {open_folder_action_, open_mod_project_action_, close_selected_action_, close_all_action_,
                         batch_replace_action_}) {
        action->setEnabled(!busy);
    }
    // Save works only while there are edits not in the project file, as
    // undo and redo while there is something to undo; Save as works
    // whenever files are open.
    const bool has_files = !busy && !session_->workspace().empty();
    save_action_->setEnabled(has_files && session_->has_unsaved_edits());
    save_as_action_->setEnabled(has_files);
    const auto& xorpad = session_->workspace().bank_options().xorpad;
    export_xorpad_action_->setEnabled(!busy && xorpad && !xorpad->empty());
    xorpad_label_->setVisible(xorpad && !xorpad->empty());
    undo_action_->setEnabled(!busy && session_->workspace().can_undo());
    redo_action_->setEnabled(!busy && session_->workspace().can_redo());
    update_navigation_actions();
}

void MainWindow::update_title() {
    const auto& workspace = session_->workspace();
    const auto changes = workspace.changes().size();
    export_tabs_->setTabText(ChangesPage,
                             changes == 0 ? tx(Text::MainChangesTab) : tx(Text::MainChangesTabCount).arg(changes));

    // "mod.wqmod — Wave Quench  •": the edits not saved in the project.
    const auto& project = session_->mod_project_file();
    QString title = QGuiApplication::applicationDisplayName();
    if (!project.empty()) {
        title = qs(project.filename()) + QStringLiteral(" — ") + title;
    }
    setWindowTitle(session_->has_unsaved_edits() ? title + QStringLiteral("  •") : title);

    const auto coverage = workspace.coverage();
    coverage_->setVisible(coverage.total != 0);
    if (coverage.total == 0) {
        coverage_->setText(QString());
    } else if (coverage.events_total != 0) {
        coverage_->setText(
            tx(Text::MainNamesFoundWithEvents)
                .arg(coverage.named)
                .arg(coverage.total)
                .arg(100.0 * static_cast<double>(coverage.named) / static_cast<double>(coverage.total), 0, 'f', 1)
                .arg(coverage.events_named)
                .arg(coverage.events_total)
                .arg(100.0 * static_cast<double>(coverage.events_named) / static_cast<double>(coverage.events_total), 0,
                     'f', 1));
    } else {
        coverage_->setText(
            tx(Text::MainNamesFound)
                .arg(coverage.named)
                .arg(coverage.total)
                .arg(100.0 * static_cast<double>(coverage.named) / static_cast<double>(coverage.total), 0, 'f', 1));
    }
}

void MainWindow::update_status() {
    const auto& workspace = session_->workspace();
    std::size_t media = 0;
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        media += workspace.file_media({wq::FileKind::Bank, i}).size();
    }
    status_->setText(workspace.empty() ? QString()
                                       : tx(Text::MainBanksPackagesEventsWemInBanks)
                                             .arg(workspace.banks().size())
                                             .arg(workspace.packages().size())
                                             .arg(workspace.hierarchy().events().size())
                                             .arg(media));
}

// ---------------------------------------------------------------- events

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            paths << url.toLocalFile();
        }
    }
    open(paths);
    event->acceptProposedAction();
}

// A resize, a move, the end of dragging a separator between the widgets.
void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && problems_) {
        update();
        if (center_) {
            center_->update();
        }
        // Qt sends this as it installs the palette, before the style sheet is ready.
        QTimer::singleShot(0, this, [this] {
            refresh_content();
            update_problems();
        });
    }
}

bool MainWindow::event(QEvent* event) {
    switch (event->type()) {
        case QEvent::Resize:
        case QEvent::Move:
        case QEvent::WindowStateChange:
        case QEvent::MouseButtonRelease:
            if (layout_timer_) {
                layout_timer_->start();
            }
            break;
        default: break;
    }
    return QMainWindow::event(event);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress) {
        const auto* widget = qobject_cast<const QWidget*>(watched);
        const auto* key = static_cast<QKeyEvent*>(event);
        if (widget && in_window(*widget, *this) && key->modifiers() == Qt::AltModifier &&
            (key->key() == Qt::Key_Left || key->key() == Qt::Key_Right)) {
            if (!key->isAutoRepeat()) {
                navigate_history(key->key() == Qt::Key_Left ? -1 : 1);
            }
            return true;
        }
    }
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease ||
        event->type() == QEvent::MouseButtonDblClick) {
        const auto* widget = qobject_cast<const QWidget*>(watched);
        const auto button = static_cast<QMouseEvent*>(event)->button();
        if (widget && in_window(*widget, *this) && (button == Qt::BackButton || button == Qt::ForwardButton)) {
            if (event->type() != QEvent::MouseButtonRelease) {
                navigate_history(button == Qt::BackButton ? -1 : 1);
            }
            return true;
        }
    }
    if (layout_timer_ && (watched->parent() == this || watched->parent() == center_) &&
        (qobject_cast<QDockWidget*>(watched) || qobject_cast<QToolBar*>(watched)) &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        layout_timer_->start();
    }
    return QMainWindow::eventFilter(watched, event);
}

// Space plays or stops the player anywhere in the window, also on a button or
// a field just clicked. The lists and the player panel have their own space
// (the chosen row), which comes first; typed text keeps its spaces.
bool MainWindow::space_plays(QObject* receiver, const QKeyEvent& key) {
    if (key.key() != Qt::Key_Space || key.modifiers() != Qt::NoModifier) {
        return false;
    }
    const auto* widget = qobject_cast<const QWidget*>(receiver);
    if (!widget || !in_window(*widget, *this) || takes_text(*widget)) {
        return false;
    }
    if (!key.isAutoRepeat()) {
        player_->stop_or_play();
    }
    return true;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!may_drop_edits(Text::MainExitTitle, Text::MainThereAreUnsavedChangesExitWithout)) {
        event->ignore();
        return;
    }
    save_layout();
    layout_timer_->stop();
    for (auto* dialog : findChildren<QDialog*>(QStringLiteral("versionCompareDialog"), Qt::FindDirectChildrenOnly))
        dialog->reject();
    event->accept();
}

QIcon swatch_icon(const QColor& color) {
    constexpr int kSize = 12;
    constexpr int kScale = 2;
    QPixmap pixmap(kSize * kScale, kSize * kScale);
    pixmap.fill(Qt::transparent);
    pixmap.setDevicePixelRatio(kScale);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor border = color.lightnessF() > 0.55 ? color.darker(135) : color.lighter(135);
    border.setAlpha(180);
    painter.setPen(QPen(border, 1.0));
    painter.setBrush(color);
    painter.drawEllipse(QRectF(1.0, 1.0, kSize - 2.0, kSize - 2.0));
    return QIcon(pixmap);
}

}  // namespace wq::gui
