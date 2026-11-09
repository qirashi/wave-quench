#include "main_window.h"

#include "application.h"
#include "busy_bar.h"
#include "card.h"
#include "changes_view.h"
#include "contents_view.h"
#include "events_list.h"
#include "explorer_view.h"
#include "gui_text.h"
#include "icons.h"
#include "log_view.h"
#include "media_actions.h"
#include "name_bases_dialog.h"
#include "open_dialogs.h"
#include "playback.h"
#include "project_actions.h"
#include "property_editor.h"
#include "qt_text.h"
#include "session.h"
#include "sound_converter.h"
#include "style.h"
#include "title_bar.h"
#include "transport.h"

#include <QAbstractButton>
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
#include <QProcess>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <utility>
#include <vector>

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
    close->setToolTip(tx(Text::MainCloseBringItBackFromThe));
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
    center->addWidget(card(card_head({card_title(tx(Text::MainPropertyEditor), this)}, this), card_body(properties_, this),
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
    open_action_ = new QAction(icons::get(QStringLiteral("open")), tx(Text::MainOpenFiles), this);
    open_action_->setShortcut(QKeySequence::Open);
    open_action_->setToolTip(tx(Text::MainBnkBanksPckPackagesAndWem));
    connect(open_action_, &QAction::triggered, this, &MainWindow::open_files);

    open_folder_action_ = new QAction(icons::get(QStringLiteral("open-folder")), tx(Text::MainOpenFolder), this);
    open_folder_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    open_folder_action_->setToolTip(tx(Text::MainAllBanksPackagesAndWemIn));
    connect(open_folder_action_, &QAction::triggered, this, &MainWindow::open_folder);

    save_action_ = new QAction(icons::get(QStringLiteral("save")), tx(Text::MainSave), this);
    save_action_->setShortcut(QKeySequence::Save);
    save_action_->setToolTip(tx(Text::MainWritesTheChangedFilesAsChosen));
    connect(save_action_, &QAction::triggered, this, &MainWindow::save);

    close_all_action_ = new QAction(icons::get(QStringLiteral("close")), tx(Text::MainCloseAll), this);
    connect(close_all_action_, &QAction::triggered, this, &MainWindow::close_all);

    extract_action_ = new QAction(icons::get(QStringLiteral("extract")), tx(Text::MainExtractSounds), this);
    extract_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    extract_action_->setToolTip(tx(Text::MainAllSoundsOfTheOpenFiles));
    connect(extract_action_, &QAction::triggered, this,
            [this] { media_actions::extract_everything(this, *session_); });

    replace_folder_action_ = new QAction(icons::get(QStringLiteral("replace")), tx(Text::MainReplaceSoundsFromAFolder), this);
    replace_folder_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    replace_folder_action_->setToolTip(tx(Text::MainFiles123456WavName123456Wav));
    connect(replace_folder_action_, &QAction::triggered, this,
            [this] { media_actions::replace_from_folder(this, *session_); });

    converter_action_ = new QAction(icons::get(QStringLiteral("encode")), tx(Text::MainSoundConverter), this);
    converter_action_->setToolTip(tx(Text::MainTheSoundsOfAFolderTo));
    connect(converter_action_, &QAction::triggered, this, &MainWindow::show_converter);

    name_bases_action_ = new QAction(icons::get(QStringLiteral("events")), tx(Text::MainNameBases), this);
    name_bases_action_->setToolTip(tx(Text::MainWwnamesFilesNamesOfEventsSwitches));
    connect(name_bases_action_, &QAction::triggered, this, &MainWindow::show_name_bases);

    dump_action_ = new QAction(icons::get(QStringLiteral("dump")), tx(Text::MainXMLDump), this);
    dump_action_->setToolTip(tx(Text::MainAllOpenBanksInTheWwiser));
    connect(dump_action_, &QAction::triggered, this,
            [this] { media_actions::dump_xml(this, *session_, session_->workspace().roots()); });

    project_action_ = new QAction(icons::get(QStringLiteral("extract")), tx(Text::MainWwiseProject), this);
    project_action_->setToolTip(
        tx(Text::MainTheOpenBanksAndPackagesAs));
    connect(project_action_, &QAction::triggered, this,
            [this] { project_actions::export_wwise_project(this, *session_); });

    // They work from anywhere in the window, menus closed or not.
    addActions({open_action_, open_folder_action_, save_action_, extract_action_, replace_folder_action_});
}

void MainWindow::create_menus(QMenuBar* menu_bar) {
    QMenu* file_menu = menu_bar->addMenu(tx(Text::MainFile));
    file_menu->addAction(open_action_);
    file_menu->addAction(open_folder_action_);
    file_menu->addSeparator();
    file_menu->addAction(replace_folder_action_);
    file_menu->addSeparator();
    file_menu->addAction(save_action_);
    file_menu->addSeparator();
    file_menu->addAction(close_all_action_);
    file_menu->addSeparator();
    file_menu->addAction(icons::get(QStringLiteral("exit")), tx(Text::MainExit), this, &QWidget::close);

    // What is taken out of the open files, apart from the editing.
    QMenu* export_menu = menu_bar->addMenu(tx(Text::MainExport));
    export_menu->addAction(extract_action_);
    export_menu->addAction(dump_action_);
    export_menu->addSeparator();
    export_menu->addAction(project_action_);

    // Tools that work without the open files.
    QMenu* tools_menu = menu_bar->addMenu(tx(Text::MainTools));
    tools_menu->addAction(converter_action_);
    tools_menu->addAction(name_bases_action_);

    QMenu* view_menu = menu_bar->addMenu(tx(Text::MainView));
    int number = 1;
    for (auto* dock : {explorer_dock_, events_dock_, notes_dock_, transport_dock_}) {
        // A check box instead of the icon: it shows whether the widget is open.
        QAction* action = dock->toggleViewAction();
        action->setShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(static_cast<int>(Qt::Key_0) + number++)));
        view_menu->addAction(action);
        addAction(action);
    }
    view_menu->addSeparator();
    view_menu->addAction(icons::get(QStringLiteral("fit")), tx(Text::MainDefaultLayout), this,
                         &MainWindow::default_layout);

    QMenu* settings_menu = menu_bar->addMenu(tx(Text::MainSettings));
    QMenu* theme_menu = settings_menu->addMenu(icons::get(QStringLiteral("theme")), tx(Text::MainTheme));
    auto* themes = new QActionGroup(this);
    const std::pair<QString, QString> kThemes[] = {{QString(), tx(Text::MainSystem)},
                                                   {QStringLiteral("dark"), tx(Text::MainDark)},
                                                   {QStringLiteral("light"), tx(Text::MainLight)}};
    for (const auto& [code, name] : kThemes) {
        QAction* action = theme_menu->addAction(name);
        action->setCheckable(true);
        action->setChecked(code == theme());
        themes->addAction(action);
        connect(action, &QAction::triggered, this, [code] { set_theme(code); });
    }
    create_language_menu(settings_menu);

    QMenu* help_menu = menu_bar->addMenu(tx(Text::MainHelp));
    help_menu->addAction(icons::get(QStringLiteral("info")), tx(Text::MainAbout), this, [this] { show_about(this); });
    help_menu->addAction(icons::get(QStringLiteral("library")), tx(Text::MainAboutQt), qApp, &QApplication::aboutQt);
}

// The languages by their own names, so that one is found whatever is shown.
void MainWindow::create_language_menu(QMenu* settings_menu) {
    QMenu* menu = settings_menu->addMenu(icons::get(QStringLiteral("language")), tx(Text::MainLanguage));
    auto* group = new QActionGroup(this);
    std::vector<std::pair<QString, QString>> choices = {{QString(), tx(Text::MainSystem)}};
    for (const Language language : wwtools::i18n::kLanguages) {
        choices.emplace_back(qs(wwtools::i18n::code(language)), qs(wwtools::i18n::native_name(language)));
    }
    for (const auto& [code, name] : choices) {
        QAction* action = menu->addAction(name);
        action->setCheckable(true);
        action->setChecked(code == language());
        group->addAction(action);
        connect(action, &QAction::triggered, this, [this, code] { change_language(code); });
    }
}

// The texts are set as the windows are made, so a new language needs a new
// start. The question is in the new language: it is the one chosen.
void MainWindow::change_language(const QString& code) {
    if (code == language()) {
        return;
    }
    set_language(code);
    const Language next = chosen_language(code);
    QMessageBox box(QMessageBox::Question, tx(next, Text::MainRestartTitle), tx(next, Text::MainRestartQuestion),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.button(QMessageBox::Yes)->setText(tx(next, Text::MainRestartNow));
    box.button(QMessageBox::No)->setText(tx(next, Text::MainRestartLater));
    if (box.exec() == QMessageBox::Yes) {
        restart();
    }
}

// The open files are opened again; unsaved changes are asked about first.
void MainWindow::restart() {
    QStringList files;
    for (const auto& file : session_->workspace().files()) {
        files << qs(file);
    }
    if (!close()) {
        return;
    }
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), files)) {
        QMessageBox::warning(nullptr, QStringLiteral("Wwiser Tools"),
                             tx(Text::MainCouldntStartTheProgramAgainPlease));
    }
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
    toolbar_ = new QToolBar(tx(Text::MainToolbar), this);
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

    busy_label_ = new QLabel(tx(Text::MainLoading), bar);
    busy_label_->hide();
    bar->addPermanentWidget(busy_label_);
    busy_bar_ = new BusyBar(bar);
    busy_bar_->hide();
    bar->addPermanentWidget(busy_bar_);
    bar->addPermanentWidget(separator(bar));
    coverage_ = new QLabel(bar);
    coverage_->setToolTip(tx(Text::MainHowManyObjectsHaveNamesFiles));
    bar->addPermanentWidget(coverage_);
    bar->addPermanentWidget(separator(bar));

    problems_ = new QToolButton(bar);
    problems_->setAutoRaise(true);
    problems_->setIcon(icons::get(QStringLiteral("log")));
    problems_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    problems_->setToolTip(tx(Text::MainOpenLog));
    bar->addPermanentWidget(problems_);
    const auto show_problems = [this](int count) {
        problems_->setText(count == 0 ? tx(Text::MainLog) : tx(Text::MainWarningsOpenTheLog).arg(count));
        problems_->setStyleSheet(count == 0 ? QString()
                                            : QStringLiteral("color: %1;").arg(colors::modified().name()));
        notes_tabs_->setTabText(LogPage, count == 0 ? tx(Text::MainLog) : tx(Text::MainLogCount).arg(count));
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
    notes_tabs_->addTab(icons::get(QStringLiteral("changes")), tx(Text::MainChanges));
    notes_tabs_->addTab(icons::get(QStringLiteral("log")), tx(Text::MainLog));
    notes_pages_ = new QStackedWidget(notes);
    notes_pages_->addWidget(changes_);
    notes_pages_->addWidget(log_);

    auto* layout = new QVBoxLayout(notes);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(notes_tabs_);
    layout->addWidget(notes_pages_, 1);
    connect(notes_tabs_, &QTabBar::currentChanged, notes_pages_, &QStackedWidget::setCurrentIndex);
    return add_dock(QStringLiteral("notes"), tx(Text::MainChangesAndLog), QStringLiteral("changes"), notes);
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

    explorer_dock_ = add_dock(QStringLiteral("explorer"), tx(Text::MainExplorer), QStringLiteral("tree"), explorer_);
    events_dock_ = add_dock(QStringLiteral("events"), tx(Text::CommonEvents), QStringLiteral("events"), events_);
    notes_dock_ = add_notes_dock();
    transport_dock_ = add_dock(QStringLiteral("transport"), tx(Text::MainTransport), QStringLiteral("play"), transport_);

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
    const QStringList paths = choose_files_or_folder(this, tx(Text::CommonOpen), last_folder(kOpenFolder));
    if (!paths.isEmpty()) {
        remember_folder(kOpenFolder, paths.front());
        open(paths);
    }
}

void MainWindow::open_folder() {
    const QStringList folders = choose_folders(this, tx(Text::MainOpenFolders), last_folder(kOpenFolder));
    if (!folders.isEmpty()) {
        // The next window starts beside them, not inside the first one.
        remember_folder(kOpenFolder, QFileInfo(folders.front()).absolutePath());
        open(folders);
    }
}

void MainWindow::close_all() {
    if (!session_->workspace().unsaved() ||
        QMessageBox::question(this, tx(Text::MainCloseAllTool), tx(Text::MainThereAreUnsavedChangesCloseWithout)) ==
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
    notes_tabs_->setTabText(ChangesPage, changes == 0 ? tx(Text::MainChanges) : tx(Text::MainChangesCount).arg(changes));

    const auto files = workspace.changed_files().size();
    save_action_->setText(!workspace.unsaved() || files == 0 ? tx(Text::MainSave) : tx(Text::MainSaveCount).arg(files));
    const QString name = QGuiApplication::applicationDisplayName();
    setWindowTitle(workspace.unsaved() ? name + QStringLiteral("  •") : name);

    const auto coverage = workspace.coverage();
    coverage_->setText(coverage.total == 0
                           ? QString()
                           : tx(Text::MainNamesFound)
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
    status_->setText(workspace.empty() ? tx(Text::CommonOpenBanksPackagesOrTheGame)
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

void MainWindow::closeEvent(QCloseEvent* event) {
    if (session_->workspace().unsaved() &&
        QMessageBox::question(this, tx(Text::MainExitTitle), tx(Text::MainThereAreUnsavedChangesExitWithout)) !=
            QMessageBox::Yes) {
        event->ignore();
        return;
    }
    settings().setValue(kGeometryKey, saveGeometry());
    settings().setValue(kStateKey, saveState(kLayoutVersion));
    event->accept();
}

}  // namespace wwgui
