#pragma once

#include <QMainWindow>

class QAction;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenuBar;
class QStackedWidget;
class QToolBar;
class QTreeWidget;
class QTreeWidgetItem;

// The window, in the manner of Texture Core: its own title bar with the
// menus, a tool bar, the screens chosen in the sidebar with the open files
// under them, the log and the status bar.

namespace wwgui {

class BusyBar;
class ChangesView;
class EventsView;
class LogView;
class PackageView;
class Playback;
class Session;
class TreeView;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void open(const QStringList& paths);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    enum Page { Events, Tree, Packages, Changes };

    void create_actions();
    void create_menus(QMenuBar* menu_bar);
    void create_toolbar();
    void create_status_bar();
    QWidget* create_sidebar();
    void show_page(Page page);
    void files_changed();
    void content_changed();
    void busy_changed(bool busy);
    void fill_files();
    void update_nav();
    void update_status();
    void file_clicked(QTreeWidgetItem* item);
    void open_files();
    void open_folder();
    void close_all();
    void save();
    void extract_banks();
    void dump_xml();
    void global_search();

    Session* session_ = nullptr;
    Playback* playback_ = nullptr;
    EventsView* events_ = nullptr;
    TreeView* tree_ = nullptr;
    PackageView* packages_ = nullptr;
    ChangesView* changes_ = nullptr;
    LogView* log_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QListWidget* nav_ = nullptr;
    QTreeWidget* files_ = nullptr;
    QLabel* coverage_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* busy_label_ = nullptr;
    BusyBar* busy_bar_ = nullptr;
    QLineEdit* search_ = nullptr;
    QToolBar* toolbar_ = nullptr;

    QAction* open_action_ = nullptr;
    QAction* open_folder_action_ = nullptr;
    QAction* save_action_ = nullptr;
    QAction* close_all_action_ = nullptr;
    QAction* extract_action_ = nullptr;
    QAction* dump_action_ = nullptr;
    QAction* log_action_ = nullptr;
};

}  // namespace wwgui
