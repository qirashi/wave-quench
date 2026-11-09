#include "main_window.h"

#include "application.h"
#include "busy_bar.h"
#include "card.h"
#include "changes_view.h"
#include "contents_view.h"
#include "events_list.h"
#include "explorer_view.h"
#include "icons.h"
#include "log_view.h"
#include "media_actions.h"
#include "project_actions.h"
#include "playback.h"
#include "property_editor.h"
#include "qt_text.h"
#include "session.h"
#include "name_bases_dialog.h"
#include "open_dialogs.h"
#include "sound_converter.h"
#include "style.h"
#include "title_bar.h"
#include "transport.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace wwgui {
namespace {

const QString kOpenFolder = QStringLiteral("open");
const QString kGeometryKey = QStringLiteral("ui/geometry");
const QString kStateKey = QStringLiteral("ui/state");
// The layout of the widgets; a state saved by another version is dropped.
constexpr int kLayoutVersion = 3;
enum NotesPage { ChangesPage, LogPage };

// A thin line between the parts of the status bar (Texture Core).
QFrame* separator(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Plain);
    line->setForegroundRole(QPalette::Mid);
    line->setFixedHeight(14);
    return line;
}

QToolButton* close_button(QDockWidget* dock) {
    auto* close = new QToolButton(dock);
    close->setIcon(icons::get(QStringLiteral("close")));
    close->setIconSize(QSize(12, 12));
    close->setAutoRaise(true);
    close->setToolTip(MainWindow::tr("Закрыть (вернуть — меню «Вид»)"));
    QObject::connect(close, &QToolButton::clicked, dock, &QDockWidget::close);
    return close;
}

// The head of a widget's card: its name and the close button. The free space
// drags the widget out (QDockWidget gets the mouse events the label ignores).
QFrame* dock_title(QDockWidget* dock) {
    QLabel* label = card_title(dock->windowTitle(), dock);
    QObject::connect(dock, &QDockWidget::windowTitleChanged, label, &QLabel::setText);
    return card_head({label, nullptr, close_button(dock)}, dock);
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setObjectName(QStringLiteral("mainWindow"));
    session_ = new Session(this);
    playback_ = new Playback(*session_, this);
    setWindowTitle(QGuiApplication::applicationDisplayName());
    setAcceptDrops(true);

    create_actions();
    auto* menu_bar = new QMenuBar(this);
    create_toolbar();

    properties_ = new PropertyEditor(*session_, this);
    contents_ = new ContentsView(*session_, this);
    auto* center = new QSplitter(Qt::Vertical, this);
    center->setHandleWidth(6);
    center->setChildrenCollapsible(false);
    center->addWidget(card(card_head({card_title(tr("Редактор свойств"), this)}, this), card_body(properties_, this),
                           center));
    center->addWidget(contents_);
    center->setStretchFactor(1, 1);
    center->setSizes({430, 400});
    setCentralWidget(center);

    create_docks();
    create_menus(menu_bar);
    installTitleBar(this, menu_bar);
    create_status_bar();

    connect(session_, &Session::message, log_, &LogView::add);
    connect(session_, &Session::files_changed, this, &MainWindow::files_changed);
    connect(session_, &Session::content_changed, this, &MainWindow::content_changed);
    connect(session_, &Session::focus, this, &MainWindow::focus);
    connect(session_, &Session::busy_changed, this, &MainWindow::busy_changed);

    connect(explorer_, &ExplorerView::selected, this, [this](const Target& t) { select(t, Origin::Explorer); });
    connect(events_, &EventsList::selected, this, [this](const Target& t) { select(t, Origin::Events); });
    connect(contents_, &ContentsView::selected, this, [this](const Target& t) { select(t, Origin::Contents); });
    connect(contents_, &ContentsView::opened, this, [this](const Target& t) { select(t, Origin::Link); });
    connect(properties_, &PropertyEditor::navigate, this, [this](const Target& t) { select(t, Origin::Link); });
    const auto play = [this](const Target& t) { transport_->play(t); };
    connect(explorer_, &ExplorerView::play_requested, this, play);
    connect(events_, &EventsList::play_requested, this, play);
    connect(contents_, &ContentsView::play_requested, this, play);
    connect(properties_, &PropertyEditor::play_requested, this, play);

    // After the title bar: the caption has to be gone before the geometry comes back.
    if (!restoreGeometry(settings().value(kGeometryKey).toByteArray())) {
        resize(1440, 900);
    }
    restoreState(settings().value(kStateKey).toByteArray(), kLayoutVersion);
    files_changed();
}

MainWindow::~MainWindow() = default;

// ---------------------------------------------------------------- menus and bars

void MainWindow::create_actions() {
    open_action_ = new QAction(icons::get(QStringLiteral("open")), tr("&Открыть файлы…"), this);
    open_action_->setShortcut(QKeySequence::Open);
    open_action_->setToolTip(tr("Банки .bnk, пакеты .pck и .wem; кнопка «Выбрать эту папку» открывает папку целиком"));
    connect(open_action_, &QAction::triggered, this, &MainWindow::open_files);

    open_folder_action_ = new QAction(icons::get(QStringLiteral("open-folder")), tr("Открыть &папку…"), this);
    open_folder_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    open_folder_action_->setToolTip(tr("Все банки, пакеты и .wem в папках и вложенных; "
                                       "можно выбрать несколько папок, например SFX и языковую"));
    connect(open_folder_action_, &QAction::triggered, this, &MainWindow::open_folder);

    save_action_ = new QAction(icons::get(QStringLiteral("save")), tr("&Сохранить"), this);
    save_action_->setShortcut(QKeySequence::Save);
    save_action_->setToolTip(tr("Записывает изменённые файлы, как выбрано в виджете «Изменения»"));
    connect(save_action_, &QAction::triggered, this, &MainWindow::save);

    close_all_action_ = new QAction(icons::get(QStringLiteral("close")), tr("&Закрыть всё"), this);
    connect(close_all_action_, &QAction::triggered, this, &MainWindow::close_all);

    extract_action_ = new QAction(icons::get(QStringLiteral("extract")), tr("&Извлечь звуки…"), this);
    extract_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    extract_action_->setToolTip(tr("Все звуки открытых файлов: .wem как есть, WAV, FLAC или Ogg Vorbis, "
                                   "с понятными именами"));
    connect(extract_action_, &QAction::triggered, this,
            [this] { media_actions::extract_everything(this, *session_); });

    replace_folder_action_ = new QAction(icons::get(QStringLiteral("replace")), tr("&Заменить звуки из папки…"), this);
    replace_folder_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    replace_folder_action_->setToolTip(tr("Файлы «123456.wav», «имя [123456].wav» или «Имя события.wav» встают на "
                                          "места своих .wem; сначала — отчёт, что заменится"));
    connect(replace_folder_action_, &QAction::triggered, this,
            [this] { media_actions::replace_from_folder(this, *session_); });

    converter_action_ = new QAction(icons::get(QStringLiteral("encode")), tr("&Конвертер звука…"), this);
    converter_action_->setToolTip(tr("Звуки папки в WAV, FLAC или Ogg Vorbis: .wem, WAV, Ogg, FLAC, MP3, M4A, Opus…"));
    connect(converter_action_, &QAction::triggered, this, &MainWindow::show_converter);

    name_bases_action_ = new QAction(icons::get(QStringLiteral("events")), tr("&Базы имён…"), this);
    name_bases_action_->setToolTip(tr("Файлы .wwnames: имена событий, переключателей, состояний, параметров и шин "
                                      "для банков без имён"));
    connect(name_bases_action_, &QAction::triggered, this, &MainWindow::show_name_bases);

    dump_action_ = new QAction(icons::get(QStringLiteral("dump")), tr("&Дамп XML…"), this);
    dump_action_->setToolTip(tr("Все открытые банки в формате wwiser -d xml"));
    connect(dump_action_, &QAction::triggered, this,
            [this] { media_actions::dump_xml(this, *session_, session_->workspace().roots()); });

    project_action_ = new QAction(icons::get(QStringLiteral("extract")), tr("&Проект Wwise…"), this);
    project_action_->setToolTip(
        tr("Открытые банки и пакеты как проект Wwise 2019.2: объекты, события, шины, звук в WAV"));
    connect(project_action_, &QAction::triggered, this,
            [this] { project_actions::export_wwise_project(this, *session_); });

    // They work from anywhere in the window, menus closed or not.
    addActions({open_action_, open_folder_action_, save_action_, extract_action_, replace_folder_action_});
}

void MainWindow::create_menus(QMenuBar* menu_bar) {
    QMenu* file_menu = menu_bar->addMenu(tr("&Файл"));
    file_menu->addAction(open_action_);
    file_menu->addAction(open_folder_action_);
    file_menu->addSeparator();
    file_menu->addAction(replace_folder_action_);
    file_menu->addSeparator();
    file_menu->addAction(save_action_);
    file_menu->addSeparator();
    file_menu->addAction(close_all_action_);
    file_menu->addSeparator();
    file_menu->addAction(icons::get(QStringLiteral("exit")), tr("&Выход"), this, &QWidget::close);

    // What is taken out of the open files, apart from the editing.
    QMenu* export_menu = menu_bar->addMenu(tr("&Экспорт"));
    export_menu->addAction(extract_action_);
    export_menu->addAction(dump_action_);
    export_menu->addSeparator();
    export_menu->addAction(project_action_);

    // Tools that work without the open files.
    QMenu* tools_menu = menu_bar->addMenu(tr("&Утилиты"));
    tools_menu->addAction(converter_action_);
    tools_menu->addAction(name_bases_action_);

    QMenu* view_menu = menu_bar->addMenu(tr("&Вид"));
    int number = 1;
    for (auto* dock : {explorer_dock_, events_dock_, notes_dock_, transport_dock_}) {
        // A check box instead of the icon: it shows whether the widget is open.
        QAction* action = dock->toggleViewAction();
        action->setShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(static_cast<int>(Qt::Key_0) + number++)));
        view_menu->addAction(action);
        addAction(action);
    }
    view_menu->addSeparator();
    view_menu->addAction(icons::get(QStringLiteral("fit")), tr("&Раскладка по умолчанию"), this,
                         &MainWindow::default_layout);

    QMenu* settings_menu = menu_bar->addMenu(tr("&Настройки"));
    QMenu* theme_menu = settings_menu->addMenu(icons::get(QStringLiteral("theme")), tr("&Тема"));
    auto* themes = new QActionGroup(this);
    const std::pair<QString, QString> kThemes[] = {{QString(), tr("Как в системе")},
                                                   {QStringLiteral("dark"), tr("Тёмная")},
                                                   {QStringLiteral("light"), tr("Светлая")}};
    for (const auto& [code, name] : kThemes) {
        QAction* action = theme_menu->addAction(name);
        action->setCheckable(true);
        action->setChecked(code == theme());
        themes->addAction(action);
        connect(action, &QAction::triggered, this, [code] { set_theme(code); });
    }

    QMenu* help_menu = menu_bar->addMenu(tr("&Справка"));
    help_menu->addAction(icons::get(QStringLiteral("info")), tr("&О программе…"), this, [this] { show_about(this); });
    help_menu->addAction(icons::get(QStringLiteral("library")), tr("О &Qt…"), qApp, &QApplication::aboutQt);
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

void MainWindow::show_name_bases() {
    if (!name_bases_) {
        name_bases_ = new NameBasesDialog(*session_, this);
    }
    name_bases_->show();
    name_bases_->raise();
    name_bases_->activateWindow();
}

void MainWindow::create_toolbar() {
    toolbar_ = new QToolBar(tr("Панель инструментов"), this);
    toolbar_->setObjectName(QStringLiteral("mainToolBar"));
    toolbar_->setMovable(false);
    toolbar_->setIconSize(QSize(18, 18));
    toolbar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar_->toggleViewAction()->setEnabled(false);
    toolbar_->addAction(open_action_);
    toolbar_->addAction(open_folder_action_);
    toolbar_->addAction(save_action_);
    toolbar_->widgetForAction(save_action_)->setObjectName(QStringLiteral("primaryButton"));
    addToolBar(Qt::TopToolBarArea, toolbar_);
}

void MainWindow::create_status_bar() {
    auto* bar = statusBar();
    status_ = new QLabel(bar);
    status_->setContentsMargins(4, 0, 6, 0);
    bar->addWidget(status_, 1);

    busy_label_ = new QLabel(tr("Загрузка…"), bar);
    busy_label_->hide();
    bar->addPermanentWidget(busy_label_);
    busy_bar_ = new BusyBar(bar);
    busy_bar_->hide();
    bar->addPermanentWidget(busy_bar_);
    bar->addPermanentWidget(separator(bar));
    coverage_ = new QLabel(bar);
    coverage_->setToolTip(tr("Для скольких объектов найдены имена: файлы рядом с банками, wwnames.txt и "
                             "wwnames.db3 рядом с программой"));
    bar->addPermanentWidget(coverage_);
    bar->addPermanentWidget(separator(bar));

    problems_ = new QToolButton(bar);
    problems_->setAutoRaise(true);
    problems_->setIcon(icons::get(QStringLiteral("log")));
    problems_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    problems_->setToolTip(tr("Открыть лог"));
    bar->addPermanentWidget(problems_);
    const auto show_problems = [this](int count) {
        problems_->setText(count == 0 ? tr("Лог") : tr("Предупреждений: %1 — открыть лог").arg(count));
        problems_->setStyleSheet(count == 0 ? QString()
                                            : QStringLiteral("color: %1;").arg(colors::modified().name()));
        notes_tabs_->setTabText(LogPage, count == 0 ? tr("Лог") : tr("Лог · %1").arg(count));
        notes_tabs_->setTabTextColor(LogPage, count == 0 ? QColor() : colors::modified());
    };
    show_problems(0);
    connect(log_, &LogView::problems_changed, this, show_problems);
    connect(problems_, &QToolButton::clicked, this, [this] { show_notes(LogPage); });
}

// ---------------------------------------------------------------- widgets

QDockWidget* MainWindow::add_dock(const QString& name, const QString& title, const QString& icon, QWidget* content) {
    auto* dock = new QDockWidget(title, this);
    dock->setObjectName(name);
    dock->setWindowIcon(icons::get(icon));
    dock->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable |
                      QDockWidget::DockWidgetFloatable);
    dock->setTitleBarWidget(dock_title(dock));
    dock->setWidget(card_body(content, dock));
    return dock;
}

// The changes and the log share a widget, switched by tabs as in the explorer.
QDockWidget* MainWindow::add_notes_dock() {
    auto* notes = new QWidget(this);
    notes_tabs_ = new QTabBar(notes);
    notes_tabs_->setDrawBase(false);
    notes_tabs_->setExpanding(false);
    notes_tabs_->addTab(icons::get(QStringLiteral("changes")), tr("Изменения"));
    notes_tabs_->addTab(icons::get(QStringLiteral("log")), tr("Лог"));
    notes_pages_ = new QStackedWidget(notes);
    notes_pages_->addWidget(changes_);
    notes_pages_->addWidget(log_);

    auto* layout = new QVBoxLayout(notes);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(notes_tabs_);
    layout->addWidget(notes_pages_, 1);
    connect(notes_tabs_, &QTabBar::currentChanged, notes_pages_, &QStackedWidget::setCurrentIndex);
    return add_dock(QStringLiteral("notes"), tr("Изменения и лог"), QStringLiteral("changes"), notes);
}

void MainWindow::show_notes(int page) {
    notes_dock_->show();
    notes_dock_->raise();
    notes_tabs_->setCurrentIndex(page);
}

void MainWindow::create_docks() {
    explorer_ = new ExplorerView(*session_, this);
    events_ = new EventsList(*session_, this);
    changes_ = new ChangesView(*session_, this);
    log_ = new LogView(this);
    transport_ = new Transport(*session_, *playback_, this);

    explorer_dock_ = add_dock(QStringLiteral("explorer"), tr("Проводник"), QStringLiteral("tree"), explorer_);
    events_dock_ = add_dock(QStringLiteral("events"), tr("События"), QStringLiteral("events"), events_);
    notes_dock_ = add_notes_dock();
    transport_dock_ = add_dock(QStringLiteral("transport"), tr("Транспорт"), QStringLiteral("play"), transport_);

    setDockOptions(QMainWindow::AnimatedDocks | QMainWindow::AllowNestedDocks | QMainWindow::AllowTabbedDocks);
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
    setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::TopRightCorner, Qt::RightDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
    default_layout();
}

void MainWindow::default_layout() {
    for (auto* dock : {explorer_dock_, events_dock_, notes_dock_, transport_dock_}) {
        dock->setFloating(false);
        dock->show();
    }
    addDockWidget(Qt::LeftDockWidgetArea, explorer_dock_);
    splitDockWidget(explorer_dock_, events_dock_, Qt::Vertical);
    addDockWidget(Qt::RightDockWidgetArea, notes_dock_);
    splitDockWidget(notes_dock_, transport_dock_, Qt::Vertical);
    notes_tabs_->setCurrentIndex(ChangesPage);
    resizeDocks({explorer_dock_, notes_dock_}, {320, 330}, Qt::Horizontal);
    resizeDocks({explorer_dock_, events_dock_}, {460, 360}, Qt::Vertical);
    resizeDocks({notes_dock_, transport_dock_}, {420, 400}, Qt::Vertical);
}

// ---------------------------------------------------------------- selection

void MainWindow::select(const Target& target, Origin origin) {
    properties_->show_target(target);
    if (origin != Origin::Contents) {
        contents_->show_target(target);
    }
    transport_->choose(target);
    if (origin == Origin::Link && target.kind == Target::Kind::Object) {
        explorer_->reveal(*target.object);
    }
}

// ---------------------------------------------------------------- files

void MainWindow::open(const QStringList& paths) {
    if (!paths.isEmpty()) {
        session_->open(paths);
    }
}

void MainWindow::open_files() {
    const QStringList paths = choose_files_or_folder(this, tr("Открыть"), last_folder(kOpenFolder));
    if (!paths.isEmpty()) {
        remember_folder(kOpenFolder, paths.front());
        open(paths);
    }
}

void MainWindow::open_folder() {
    const QStringList folders = choose_folders(this, tr("Открыть папки"), last_folder(kOpenFolder));
    if (!folders.isEmpty()) {
        // The next window starts beside them, not inside the first one.
        remember_folder(kOpenFolder, QFileInfo(folders.front()).absolutePath());
        open(folders);
    }
}

void MainWindow::close_all() {
    if (!session_->workspace().unsaved() ||
        QMessageBox::question(this, tr("Закрыть всё"), tr("Есть несохранённые изменения. Закрыть без них?")) ==
            QMessageBox::Yes) {
        session_->close_all();
    }
}

void MainWindow::save() {
    show_notes(ChangesPage);
    changes_->save();
}

void MainWindow::files_changed() {
    explorer_->rebuild();
    events_->rebuild();
    contents_->rebuild();
    properties_->rebuild();
    transport_->rebuild();
    changes_->refresh();
    update_title();
    update_status();
}

// After a structure edit: the object (in its new tree) shown everywhere.
void MainWindow::focus(std::int64_t id) {
    if (const auto* object = session_->workspace().hierarchy().object(id)) {
        select(Target::of_object(*object), Origin::Link);
    }
}

void MainWindow::content_changed() {
    explorer_->refresh();
    events_->refresh();
    contents_->refresh();
    properties_->refresh();
    changes_->refresh();
    update_title();
    update_status();
}

void MainWindow::busy_changed(bool busy) {
    busy_label_->setVisible(busy);
    busy_bar_->setVisible(busy);
    save_action_->setEnabled(!busy);
    close_all_action_->setEnabled(!busy);
    replace_folder_action_->setEnabled(!busy);
    update_status();
}

void MainWindow::update_title() {
    const auto& workspace = session_->workspace();
    const auto changes = workspace.changes().size();
    notes_tabs_->setTabText(ChangesPage, changes == 0 ? tr("Изменения") : tr("Изменения · %1").arg(changes));

    const auto files = workspace.changed_files().size();
    save_action_->setText(!workspace.unsaved() || files == 0 ? tr("&Сохранить") : tr("&Сохранить · %1").arg(files));
    const QString name = QGuiApplication::applicationDisplayName();
    setWindowTitle(workspace.unsaved() ? name + QStringLiteral("  •") : name);

    const auto coverage = workspace.coverage();
    coverage_->setText(coverage.total == 0
                           ? QString()
                           : tr("Имена: %1 из %2 (%3%)")
                                 .arg(coverage.named)
                                 .arg(coverage.total)
                                 .arg(100.0 * static_cast<double>(coverage.named) / static_cast<double>(coverage.total),
                                      0, 'f', 1));
}

void MainWindow::update_status() {
    const auto& workspace = session_->workspace();
    std::size_t media = 0;
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        media += workspace.file_media({wwtools::FileKind::Bank, i}).size();
    }
    status_->setText(workspace.empty() ? tr("Откройте банки, пакеты или папку игры — или перетащите их в окно")
                                       : tr("Банков: %1 · пакетов: %2 · событий: %3 · .wem в банках: %4")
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

void MainWindow::closeEvent(QCloseEvent* event) {
    if (session_->workspace().unsaved() &&
        QMessageBox::question(this, tr("Выход"), tr("Есть несохранённые изменения. Выйти без сохранения?")) !=
            QMessageBox::Yes) {
        event->ignore();
        return;
    }
    settings().setValue(kGeometryKey, saveGeometry());
    settings().setValue(kStateKey, saveState(kLayoutVersion));
    event->accept();
}

}  // namespace wwgui
