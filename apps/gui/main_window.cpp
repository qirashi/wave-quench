#include "main_window.hpp"

#include "application.hpp"
#include "blocks.hpp"
#include "busy_bar.hpp"
#include "changes_view.hpp"
#include "events_view.hpp"
#include "icons.hpp"
#include "log_view.hpp"
#include "package_view.hpp"
#include "playback.hpp"
#include "qt_text.hpp"
#include "session.hpp"
#include "style.hpp"
#include "title_bar.hpp"
#include "tree_view.hpp"

#include <wwiser/xml_dumper.hpp>

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QShortcut>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <exception>
#include <tuple>

namespace wwgui {
namespace {

const QString kOpenFolder = QStringLiteral("open");
const QString kExtractFolder = QStringLiteral("extract");
const QString kGeometryKey = QStringLiteral("ui/geometry");
const QString kStateKey = QStringLiteral("ui/state");
constexpr int kFileRole = Qt::UserRole + 1;  // "kind:index" of a file row

QString file_key(wwtools::FileRef file) {
    return QStringLiteral("%1:%2").arg(static_cast<int>(file.kind)).arg(file.index);
}

std::optional<wwtools::FileRef> parse_key(const QString& key) {
    const auto parts = key.split(QLatin1Char(':'));
    if (parts.size() != 2) {
        return std::nullopt;
    }
    return wwtools::FileRef{static_cast<wwtools::FileKind>(parts[0].toInt()), parts[1].toULongLong()};
}

// A thin line between the parts of the status bar (Texture Core).
QFrame* separator(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Plain);
    line->setForegroundRole(QPalette::Mid);
    line->setFixedHeight(14);
    return line;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    session_ = new Session(this);
    setWindowTitle(QGuiApplication::applicationDisplayName());
    setAcceptDrops(true);

    create_actions();
    auto* menu_bar = new QMenuBar(this);
    create_menus(menu_bar);
    installTitleBar(this, menu_bar);
    create_toolbar();

    playback_ = new Playback(*session_, this);
    events_ = new EventsView(*session_, *playback_, this);
    tree_ = new TreeView(*session_, this);
    packages_ = new PackageView(*session_, *playback_, this);
    changes_ = new ChangesView(*session_, this);
    log_ = new LogView(this);

    pages_ = new QStackedWidget(this);
    pages_->addWidget(events_);
    pages_->addWidget(tree_);
    pages_->addWidget(packages_);
    pages_->addWidget(changes_);

    auto* work = new QSplitter(Qt::Vertical, this);
    work->setHandleWidth(8);
    work->setChildrenCollapsible(false);
    work->addWidget(pages_);
    work->addWidget(log_);
    work->setStretchFactor(0, 1);
    work->setSizes({700, 170});

    auto* main = new QSplitter(Qt::Horizontal, this);
    main->setHandleWidth(8);
    main->setChildrenCollapsible(false);
    main->addWidget(create_sidebar());
    main->addWidget(work);
    main->setStretchFactor(1, 1);
    main->setSizes({250, 1190});

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(6, 4, 6, 2);
    layout->addWidget(main);
    setCentralWidget(central);

    create_status_bar();

    connect(session_, &Session::message, log_, &LogView::add);
    connect(session_, &Session::files_changed, this, &MainWindow::files_changed);
    connect(session_, &Session::content_changed, this, &MainWindow::content_changed);
    connect(session_, &Session::busy_changed, this, &MainWindow::busy_changed);
    connect(log_action_, &QAction::toggled, log_, &QWidget::setVisible);
    connect(events_, &EventsView::show_in_tree, this, [this](const wwiser::Object* object) {
        show_page(Tree);
        tree_->select(object);
    });
    connect(packages_, &PackageView::open_events, this, [this](const QString& search) {
        events_->set_search(search);
        show_page(Events);
    });

    // After the title bar: the caption has to be gone before the geometry comes back.
    if (!restoreGeometry(settings().value(kGeometryKey).toByteArray())) {
        resize(1440, 900);
    }
    restoreState(settings().value(kStateKey).toByteArray());
    files_changed();
}

MainWindow::~MainWindow() = default;

// ---------------------------------------------------------------- menus and bars

void MainWindow::create_actions() {
    open_action_ = new QAction(icons::get(QStringLiteral("open")), tr("&Открыть файлы…"), this);
    open_action_->setShortcut(QKeySequence::Open);
    open_action_->setToolTip(tr("Банки .bnk, пакеты .pck и .wem"));
    connect(open_action_, &QAction::triggered, this, &MainWindow::open_files);

    open_folder_action_ = new QAction(icons::get(QStringLiteral("open-folder")), tr("Открыть &папку…"), this);
    open_folder_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O));
    open_folder_action_->setToolTip(tr("Все банки, пакеты и .wem в папке и вложенных"));
    connect(open_folder_action_, &QAction::triggered, this, &MainWindow::open_folder);

    save_action_ = new QAction(icons::get(QStringLiteral("save")), tr("&Сохранить"), this);
    save_action_->setShortcut(QKeySequence::Save);
    save_action_->setToolTip(tr("Записывает изменённые файлы, как выбрано на экране «Изменения»"));
    connect(save_action_, &QAction::triggered, this, &MainWindow::save);

    close_all_action_ = new QAction(icons::get(QStringLiteral("close")), tr("&Закрыть всё"), this);
    connect(close_all_action_, &QAction::triggered, this, &MainWindow::close_all);

    extract_action_ = new QAction(icons::get(QStringLiteral("extract")), tr("&Извлечь все .wem банков…"), this);
    extract_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_E));
    connect(extract_action_, &QAction::triggered, this, &MainWindow::extract_banks);

    dump_action_ = new QAction(icons::get(QStringLiteral("dump")), tr("&Дамп XML…"), this);
    dump_action_->setToolTip(tr("Все открытые банки в формате wwiser -d xml"));
    connect(dump_action_, &QAction::triggered, this, &MainWindow::dump_xml);

    log_action_ = new QAction(icons::get(QStringLiteral("log")), tr("&Лог"), this);
    log_action_->setCheckable(true);
    log_action_->setChecked(true);
    log_action_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_L));

    // They work from anywhere in the window, menus closed or not.
    addActions({open_action_, open_folder_action_, save_action_, extract_action_, log_action_});
}

void MainWindow::create_menus(QMenuBar* menu_bar) {
    QMenu* file_menu = menu_bar->addMenu(tr("&Файл"));
    file_menu->addAction(open_action_);
    file_menu->addAction(open_folder_action_);
    file_menu->addSeparator();
    file_menu->addAction(save_action_);
    file_menu->addSeparator();
    file_menu->addAction(close_all_action_);
    file_menu->addSeparator();
    file_menu->addAction(icons::get(QStringLiteral("exit")), tr("&Выход"), this, &QWidget::close);

    QMenu* tools_menu = menu_bar->addMenu(tr("&Инструменты"));
    tools_menu->addAction(extract_action_);
    tools_menu->addAction(dump_action_);

    QMenu* view_menu = menu_bar->addMenu(tr("&Вид"));
    const std::tuple<Page, const char*, QString> pages[] = {
        {Events, "events", tr("&События")},
        {Tree, "tree", tr("&Структура банка")},
        {Packages, "package", tr("&Пакеты .pck")},
        {Changes, "changes", tr("&Изменения")},
    };
    for (const auto& [page, icon, text] : pages) {
        QAction* action = view_menu->addAction(icons::get(QLatin1StringView(icon)), text);
        action->setShortcut(QKeySequence(Qt::CTRL | static_cast<Qt::Key>(static_cast<int>(Qt::Key_1) + page)));
        connect(action, &QAction::triggered, this, [this, page] { show_page(page); });
        addAction(action);
    }
    view_menu->addSeparator();
    view_menu->addAction(log_action_);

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

void MainWindow::create_toolbar() {
    toolbar_ = new QToolBar(tr("Панель инструментов"), this);
    toolbar_->setObjectName(QStringLiteral("mainToolBar"));
    toolbar_->setMovable(false);
    toolbar_->setIconSize(QSize(18, 18));
    toolbar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toolbar_->addAction(open_action_);
    toolbar_->addAction(open_folder_action_);
    toolbar_->addAction(save_action_);
    toolbar_->addSeparator();
    toolbar_->addAction(extract_action_);
    toolbar_->addAction(dump_action_);

    auto* spacer = new QWidget(toolbar_);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar_->addWidget(spacer);

    search_ = new QLineEdit(toolbar_);
    search_->setPlaceholderText(tr("Поиск по имени или ID   Ctrl+K"));
    search_->setToolTip(tr("Enter: ID объекта открывает его в структуре банка, остальное — фильтр событий"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);
    search_->setFixedWidth(340);
    toolbar_->addWidget(search_);
    addToolBar(Qt::TopToolBarArea, toolbar_);

    connect(search_, &QLineEdit::returnPressed, this, &MainWindow::global_search);
    auto* focus_search = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_K), this);
    connect(focus_search, &QShortcut::activated, this, [this] {
        search_->setFocus();
        search_->selectAll();
    });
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
}

QWidget* MainWindow::create_sidebar() {
    auto* sidebar = new QWidget(this);
    sidebar->setMinimumWidth(200);

    nav_ = new QListWidget(sidebar);
    nav_->setIconSize(QSize(18, 18));
    const std::pair<const char*, QString> pages[] = {
        {"events", tr("События")}, {"tree", tr("Структура банка")}, {"package", tr("Пакеты .pck")},
        {"changes", tr("Изменения")}};
    for (const auto& [icon, text] : pages) {
        auto* item = new QListWidgetItem(icons::get(QLatin1StringView(icon)), text, nav_);
        item->setSizeHint(QSize(0, 30));
    }
    nav_->setFixedHeight(4 * 30 + 8);
    nav_->setCurrentRow(Events);

    files_ = new QTreeWidget(sidebar);
    files_->setHeaderHidden(true);
    files_->setRootIsDecorated(true);
    files_->setIndentation(14);

    auto* title = new QLabel(tr("Открытые файлы"), sidebar);
    title->setObjectName(QStringLiteral("sectionTitle"));

    auto* layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(list_block(nav_, sidebar));
    layout->addWidget(title);
    layout->addWidget(list_block(files_, sidebar), 1);

    connect(nav_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0) {
            pages_->setCurrentIndex(row);
        }
    });
    connect(files_, &QTreeWidget::itemClicked, this, &MainWindow::file_clicked);
    return sidebar;
}

void MainWindow::show_page(Page page) {
    nav_->setCurrentRow(page);
}

// ---------------------------------------------------------------- files

void MainWindow::open(const QStringList& paths) {
    if (!paths.isEmpty()) {
        session_->open(paths);
    }
}

void MainWindow::open_files() {
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Открыть"), last_folder(kOpenFolder),
        tr("Файлы Wwise (*.bnk *.pck *.wem);;Банки (*.bnk);;Пакеты (*.pck);;Все файлы (*)"));
    if (!files.isEmpty()) {
        remember_folder(kOpenFolder, files.front());
        open(files);
    }
}

void MainWindow::open_folder() {
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Открыть папку"), last_folder(kOpenFolder));
    if (!folder.isEmpty()) {
        remember_folder(kOpenFolder, folder);
        open({folder});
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
    show_page(Changes);
    changes_->save();
}

void MainWindow::files_changed() {
    events_->rebuild();
    tree_->rebuild();
    packages_->rebuild();
    changes_->refresh();
    fill_files();
    update_nav();
    update_status();
}

void MainWindow::content_changed() {
    events_->refresh();
    tree_->refresh();
    packages_->refresh();
    changes_->refresh();
    fill_files();
    update_nav();
    update_status();
}

void MainWindow::busy_changed(bool busy) {
    busy_label_->setVisible(busy);
    busy_bar_->setVisible(busy);
    save_action_->setEnabled(!busy);
    close_all_action_->setEnabled(!busy);
    update_status();
}

void MainWindow::fill_files() {
    const auto& workspace = session_->workspace();
    files_->clear();
    const auto add_group = [this](const QString& title, std::size_t count) {
        auto* group = new QTreeWidgetItem(files_, {QStringLiteral("%1  %2").arg(title).arg(count)});
        group->setForeground(0, colors::muted());
        group->setExpanded(true);
        return group;
    };
    const auto add_file = [&](QTreeWidgetItem* group, wwtools::FileRef file) {
        const bool changed = workspace.file_changed(file);
        const auto& input = workspace.input(file);
        const auto relative = input.file.lexically_relative(input.base);
        const QString name = QDir::fromNativeSeparators(qs(relative.empty() ? input.file.filename() : relative));
        auto* item = new QTreeWidgetItem(group, {(changed ? QStringLiteral("● ") : QString()) + name});
        item->setIcon(0, icons::get(icons::file_icon(file.kind)));
        item->setData(0, kFileRole, file_key(file));
        item->setToolTip(0, QDir::toNativeSeparators(qs(input.file)));
        if (changed) {
            item->setForeground(0, colors::modified());
        }
    };
    if (!workspace.banks().empty()) {
        auto* group = add_group(tr("Банки"), workspace.banks().size());
        for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
            add_file(group, {wwtools::FileKind::Bank, i});
        }
    }
    if (!workspace.packages().empty()) {
        auto* group = add_group(tr("Пакеты"), workspace.packages().size());
        for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
            add_file(group, {wwtools::FileKind::Package, i});
        }
    }
    if (!workspace.media_files().empty()) {
        auto* group = add_group(tr("Отдельные .wem"), workspace.media_files().size());
        group->setExpanded(false);
        for (std::size_t i = 0; i < workspace.media_files().size(); ++i) {
            add_file(group, {wwtools::FileKind::Media, i});
        }
    }
}

void MainWindow::update_nav() {
    const auto& workspace = session_->workspace();
    const auto changes = workspace.changes().size();
    nav_->item(Events)->setText(tr("События   %1").arg(workspace.hierarchy().events().size()));
    nav_->item(Tree)->setText(tr("Структура банка   %1").arg(workspace.banks().size()));
    nav_->item(Packages)->setText(tr("Пакеты .pck   %1").arg(workspace.packages().size()));
    nav_->item(Changes)->setText(changes == 0 ? tr("Изменения") : tr("Изменения   ● %1").arg(changes));
    nav_->item(Changes)->setForeground(changes == 0 ? QBrush() : QBrush(colors::modified()));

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
                                       : tr("Банков: %1 · пакетов: %2 · .wem в банках: %3")
                                             .arg(workspace.banks().size())
                                             .arg(workspace.packages().size())
                                             .arg(media));
}

void MainWindow::file_clicked(QTreeWidgetItem* item) {
    const auto file = parse_key(item->data(0, kFileRole).toString());
    if (!file) {
        return;
    }
    const auto& workspace = session_->workspace();
    if (file->kind == wwtools::FileKind::Bank) {
        tree_->show_bank(workspace.banks()[file->index].root.get());
        show_page(Tree);
    } else if (file->kind == wwtools::FileKind::Package) {
        packages_->show_package(file->index);
        show_page(Packages);
    } else {
        events_->set_search(id_text(workspace.media_files()[file->index].id));
        show_page(Events);
    }
}

void MainWindow::global_search() {
    const QString text = search_->text().trimmed();
    bool number = false;
    const qlonglong id = text.toLongLong(&number);
    if (number && tree_->select_object(id)) {
        show_page(Tree);
        return;
    }
    events_->set_search(text);
    show_page(Events);
}

void MainWindow::extract_banks() {
    const auto& workspace = session_->workspace();
    if (workspace.banks().empty()) {
        return;
    }
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Извлечь .wem банков"), last_folder(kExtractFolder));
    if (folder.isEmpty()) {
        return;
    }
    remember_folder(kExtractFolder, folder);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    int written = 0;
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        const wwtools::FileRef file{wwtools::FileKind::Bank, i};
        const QString bank_folder = QDir(folder).filePath(qs(workspace.banks()[i].input.file.stem()));
        for (const auto& location : workspace.file_media(file)) {
            QDir().mkpath(bank_folder);
            if (write_file(QDir(bank_folder).filePath(QStringLiteral("%1.wem").arg(location.id)),
                           workspace.media_bytes(location))) {
                ++written;
            }
        }
    }
    QApplication::restoreOverrideCursor();
    session_->log(wwiser::LogLevel::Info, tr("Извлечено %1 .wem в %2").arg(written).arg(folder));
}

void MainWindow::dump_xml() {
    const auto roots = session_->workspace().roots();
    if (roots.empty()) {
        return;
    }
    const QString start = QDir(last_folder(kExtractFolder))
                              .filePath(roots.size() == 1 ? qs(roots.front()->filename()) + QStringLiteral(".xml")
                                                          : QStringLiteral("banks.xml"));
    const QString file = QFileDialog::getSaveFileName(this, tr("Дамп XML"), start, tr("XML (*.xml)"));
    if (file.isEmpty()) {
        return;
    }
    remember_folder(kExtractFolder, file);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        wwiser::write_xml_file(roots, to_path(file));
        session_->log(wwiser::LogLevel::Info, tr("Дамп записан: %1").arg(file));
    } catch (const std::exception& e) {
        session_->log(wwiser::LogLevel::Error, qs(e.what()));
    }
    QApplication::restoreOverrideCursor();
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
    settings().setValue(kStateKey, saveState());
    event->accept();
}

}  // namespace wwgui
