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
#include "layout_memory.h"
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
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <utility>
#include <vector>

namespace wwgui {
namespace {

const QString kOpenFolder = QStringLiteral("open");
const QString kWwiseFolder = QStringLiteral("wwise");
const QString kGeometryKey = QStringLiteral("ui/geometry");
const QString kStateKey = QStringLiteral("ui/state");
const QString kCenterSplitter = QStringLiteral("properties-contents");
const QList<int> kCenterSizes = {430, 400};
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
    center_ = new QSplitter(Qt::Vertical, this);
    center_->setHandleWidth(6);
    center_->setChildrenCollapsible(false);
    center_->addWidget(card(card_head({card_title(tx(Text::MainPropertyEditor), this)}, this),
                            card_body(properties_, this), center_));
    center_->addWidget(contents_);
    center_->setStretchFactor(1, 1);
    center_->setSizes(kCenterSizes);
    remember_splitter(center_, kCenterSplitter);
    setCentralWidget(center_);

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
    watch_layout();
    files_changed();
}

MainWindow::~MainWindow() = default;

// ---------------------------------------------------------------- menus and bars

void MainWindow::create_actions() {
    open_wwise_action_ = new QAction(icons::get(QStringLiteral("open")), tx(Text::MainOpenWwiseFolder), this);
    open_wwise_action_->setShortcut(QKeySequence::Open);
    open_wwise_action_->setToolTip(tx(Text::MainOpenWwiseFolderTip));
    connect(open_wwise_action_, &QAction::triggered, this, &MainWindow::open_wwise_folder);

    add_banks_action_ = new QAction(icons::get(QStringLiteral("add")), tx(Text::MainAddBanks), this);
    add_banks_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    add_banks_action_->setToolTip(tx(Text::MainAddBanksTip));
    connect(add_banks_action_, &QAction::triggered, this, &MainWindow::add_banks);

    add_folders_action_ = new QAction(icons::get(QStringLiteral("open-folder")), tx(Text::MainAddFolders), this);
    add_folders_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_O));
    add_folders_action_->setToolTip(tx(Text::MainAddFoldersTip));
    connect(add_folders_action_, &QAction::triggered, this, &MainWindow::add_folders);

    save_action_ = new QAction(icons::get(QStringLiteral("save")), tx(Text::MainSave), this);
    save_action_->setShortcut(QKeySequence::Save);
    save_action_->setToolTip(tx(Text::MainWritesTheChangedFilesAsChosen));
    connect(save_action_, &QAction::triggered, this, &MainWindow::save);

    close_selected_action_ = new QAction(icons::get(QStringLiteral("close")), tx(Text::MainCloseSelected), this);
    close_selected_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_W));
    close_selected_action_->setToolTip(tx(Text::MainCloseSelectedTip));
    connect(close_selected_action_, &QAction::triggered, this, [this] { explorer_->close_selected(); });

    close_all_action_ = new QAction(tx(Text::MainCloseAll), this);
    connect(close_all_action_, &QAction::triggered, this, &MainWindow::close_all);

    extract_action_ = new QAction(icons::get(QStringLiteral("extract")), tx(Text::MainExtractSounds), this);
    extract_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    extract_action_->setToolTip(tx(Text::MainAllSoundsOfTheOpenFiles));
    connect(extract_action_, &QAction::triggered, this,
            [this] { media_actions::extract_everything(this, *session_); });

    project_action_ = new QAction(icons::get(QStringLiteral("package")), tx(Text::MainWwiseProject), this);
    project_action_->setToolTip(tx(Text::MainTheOpenBanksAndPackagesAs));
    connect(project_action_, &QAction::triggered, this,
            [this] { project_actions::export_wwise_project(this, *session_); });

    dump_action_ = new QAction(icons::get(QStringLiteral("dump")), tx(Text::MainXMLDump), this);
    dump_action_->setToolTip(tx(Text::MainAllOpenBanksInTheWwiser));
    connect(dump_action_, &QAction::triggered, this,
            [this] { media_actions::dump_xml(this, *session_, session_->workspace().roots()); });

    undo_action_ = new QAction(icons::get(QStringLiteral("undo")), tx(Text::MainUndoLastChange), this);
    undo_action_->setShortcut(QKeySequence::Undo);
    connect(undo_action_, &QAction::triggered, this, &MainWindow::undo_last_change);

    batch_replace_action_ = new QAction(icons::get(QStringLiteral("replace")), tx(Text::MainBatchReplace), this);
    batch_replace_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_R));
    batch_replace_action_->setToolTip(tx(Text::MainBatchReplaceTip));
    connect(batch_replace_action_, &QAction::triggered, this,
            [this] { media_actions::replace_from_folder(this, *session_); });

    find_action_ = new QAction(icons::get(QStringLiteral("search")), tx(Text::MainFindInExplorer), this);
    find_action_->setShortcut(QKeySequence::Find);
    connect(find_action_, &QAction::triggered, this, &MainWindow::find_in_explorer);

    converter_action_ = new QAction(icons::get(QStringLiteral("encode")), tx(Text::MainSoundConverter), this);
    converter_action_->setToolTip(tx(Text::MainTheSoundsOfAFolderTo));
    connect(converter_action_, &QAction::triggered, this, &MainWindow::show_converter);

    name_bases_action_ = new QAction(icons::get(QStringLiteral("events")), tx(Text::MainNameBases), this);
    name_bases_action_->setToolTip(tx(Text::MainWqnFilesNamesOfEventsSwitches));
    connect(name_bases_action_, &QAction::triggered, this, &MainWindow::show_name_bases);

    // They work from anywhere in the window, menus closed or not.
    addActions({open_wwise_action_, add_banks_action_, add_folders_action_, save_action_, close_selected_action_,
                extract_action_, undo_action_, batch_replace_action_, find_action_});
}

// File, Edit, View, Tools, Settings, Help.
void MainWindow::create_menus(QMenuBar* menu_bar) {
    create_file_menu(menu_bar);
    create_edit_menu(menu_bar);
    create_view_menu(menu_bar);

    // Tools that work without the open files.
    QMenu* tools_menu = menu_bar->addMenu(tx(Text::MainTools));
    tools_menu->addAction(converter_action_);
    tools_menu->addAction(name_bases_action_);

    create_settings_menu(menu_bar);

    QMenu* help_menu = menu_bar->addMenu(tx(Text::MainHelp));
    help_menu->addAction(icons::get(QStringLiteral("info")), tx(Text::MainAbout), this, [this] { show_about(this); });
    help_menu->addAction(icons::get(QStringLiteral("library")), tx(Text::MainAboutQt), qApp, &QApplication::aboutQt);
}

// Opening: a whole Wwise folder in place of what is open, or banks and
// folders added to it. Then saving, what is taken out, closing.
void MainWindow::create_file_menu(QMenuBar* menu_bar) {
    QMenu* menu = menu_bar->addMenu(tx(Text::MainFile));
    menu->addAction(open_wwise_action_);
    menu->addAction(add_banks_action_);
    menu->addAction(add_folders_action_);
    menu->addSeparator();
    menu->addAction(save_action_);
    QMenu* export_menu = menu->addMenu(icons::get(QStringLiteral("extract")), tx(Text::MainExport));
    export_menu->addAction(extract_action_);
    export_menu->addAction(project_action_);
    export_menu->addSeparator();
    export_menu->addAction(dump_action_);
    menu->addSeparator();
    menu->addAction(close_selected_action_);
    menu->addAction(close_all_action_);
    menu->addSeparator();
    menu->addAction(icons::get(QStringLiteral("exit")), tx(Text::MainExit), this, &QWidget::close);
}

// Changes to the open files.
void MainWindow::create_edit_menu(QMenuBar* menu_bar) {
    QMenu* menu = menu_bar->addMenu(tx(Text::MainEdit));
    menu->addAction(undo_action_);
    menu->addSeparator();
    menu->addAction(batch_replace_action_);
    menu->addSeparator();
    menu->addAction(find_action_);
}

void MainWindow::create_view_menu(QMenuBar* menu_bar) {
    QMenu* menu = menu_bar->addMenu(tx(Text::MainView));
    int number = 1;
    for (auto* dock : {explorer_dock_, events_dock_, notes_dock_, transport_dock_}) {
        // A check box instead of the icon: it shows whether the widget is open.
        QAction* action = dock->toggleViewAction();
        action->setShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(static_cast<int>(Qt::Key_0) + number++)));
        menu->addAction(action);
        addAction(action);
    }
    menu->addSeparator();
    menu->addAction(icons::get(QStringLiteral("fit")), tx(Text::MainDefaultLayout), this, &MainWindow::reset_layout);
}

void MainWindow::create_settings_menu(QMenuBar* menu_bar) {
    QMenu* menu = menu_bar->addMenu(tx(Text::MainSettings));
    QMenu* theme_menu = menu->addMenu(icons::get(QStringLiteral("theme")), tx(Text::MainTheme));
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
    create_language_menu(menu);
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
        QMessageBox::warning(nullptr, QGuiApplication::applicationDisplayName(),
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
    toolbar_->addAction(open_wwise_action_);
    toolbar_->addAction(add_banks_action_);
    toolbar_->addAction(add_folders_action_);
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

// The size of the window and the widgets' places and sizes are kept as they
// change, not only on exit: a crash or a killed process keeps them too.
void MainWindow::watch_layout() {
    layout_timer_ = new QTimer(this);
    layout_timer_->setSingleShot(true);
    layout_timer_->setInterval(500);
    connect(layout_timer_, &QTimer::timeout, this, &MainWindow::save_layout);
    const auto changed = [this] { layout_timer_->start(); };
    for (auto* dock : {explorer_dock_, events_dock_, notes_dock_, transport_dock_}) {
        dock->installEventFilter(this);  // floating: moved and resized on its own
        connect(dock, &QDockWidget::dockLocationChanged, this, changed);
        connect(dock, &QDockWidget::topLevelChanged, this, changed);
        connect(dock, &QDockWidget::visibilityChanged, this, changed);
    }
}

void MainWindow::save_layout() {
    if (!isVisible()) {
        return;  // closing: kept by closeEvent while still shown
    }
    settings().setValue(kGeometryKey, saveGeometry());
    settings().setValue(kStateKey, saveState(kLayoutVersion));
}

// The menu's "default layout": the widgets and the middle as at first start.
void MainWindow::reset_layout() {
    default_layout();
    center_->setSizes(kCenterSizes);
    keep_splitter(*center_, kCenterSplitter);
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

// The game's or a mod's sound folder in place of what is open.
void MainWindow::open_wwise_folder() {
    const QString folder = choose_folder(this, tx(Text::MainOpenWwiseFolderTitle), last_folder(kWwiseFolder));
    if (folder.isEmpty() || !close_all()) {
        return;
    }
    remember_folder(kWwiseFolder, folder);
    open({folder});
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

// False if the files stay open: the unsaved changes are kept, or a load runs.
bool MainWindow::close_all() {
    if (session_->workspace().unsaved() &&
        QMessageBox::question(this, tx(Text::MainCloseAllTool), tx(Text::MainThereAreUnsavedChangesCloseWithout)) !=
            QMessageBox::Yes) {
        return false;
    }
    session_->close_all();
    return !session_->busy();
}

void MainWindow::undo_last_change() {
    if (const auto count = session_->workspace().changes().size(); count > 0) {
        session_->revert(count - 1);
    }
}

void MainWindow::find_in_explorer() {
    explorer_dock_->show();
    explorer_dock_->raise();
    explorer_->focus_filter();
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
    update_actions();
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
    update_actions();
}

void MainWindow::busy_changed(bool busy) {
    busy_label_->setVisible(busy);
    busy_bar_->setVisible(busy);
    update_status();
    update_actions();
}

// What can't run while files load, or has nothing to work on.
void MainWindow::update_actions() {
    const bool busy = session_->busy();
    for (auto* action : {open_wwise_action_, save_action_, close_selected_action_, close_all_action_,
                         batch_replace_action_}) {
        action->setEnabled(!busy);
    }
    undo_action_->setEnabled(!busy && !session_->workspace().changes().empty());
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

// A resize, a move, the end of dragging a separator between the widgets.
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
    if (layout_timer_ && (event->type() == QEvent::Resize || event->type() == QEvent::Move)) {
        layout_timer_->start();
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (session_->workspace().unsaved() &&
        QMessageBox::question(this, tx(Text::MainExitTitle), tx(Text::MainThereAreUnsavedChangesExitWithout)) !=
            QMessageBox::Yes) {
        event->ignore();
        return;
    }
    save_layout();
    layout_timer_->stop();
    event->accept();
}

}  // namespace wwgui
