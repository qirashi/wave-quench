#pragma once

#include "target.h"

#include <QMainWindow>
#include <QPointer>

class QAction;
class QDockWidget;
class QLabel;
class QMenu;
class QMenuBar;
class QSplitter;
class QStackedWidget;
class QTabBar;
class QTimer;
class QToolBar;
class QToolButton;

// The window: the property editor and the contents in
// the middle; around them widgets that can be moved, put in tabs, floated and
// closed: the explorer and the events on the left, the changes with the log
// (one widget, two tabs) and the transport on the right. The title bar with the menus, the tool bar
// and the status bar are Texture Core's.

namespace wq {
struct LinkedFiles;
}  // namespace wq

namespace wq::gui {

class BusyBar;
class ChangesView;
class ContentsView;
class EventsList;
class ExplorerView;
class LogView;
class Playback;
class PropertyEditor;
class Session;
class EventSearchDialog;
class NameBasesDialog;
class SoundConverter;
class Transport;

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
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Where a selection comes from: the contents keep their rows when one of
    // them is selected; a link also shows the object in the explorer.
    enum class Origin { Explorer, Events, Contents, Link };

    void create_actions();
    void create_menus(QMenuBar* menu_bar);
    void create_file_menu(QMenuBar* menu_bar);
    void create_project_menu(QMenu* export_menu);
    void create_edit_menu(QMenuBar* menu_bar);
    void create_view_menu(QMenuBar* menu_bar);
    void create_settings_menu(QMenuBar* menu_bar);
    void create_toolbar();
    void create_status_bar();
    void create_docks();
    QDockWidget* add_dock(const QString& name, const QString& title, const QString& icon, QWidget* content);
    QDockWidget* add_notes_dock();
    void show_notes(int page);
    void default_layout();
    void reset_layout();
    void watch_layout();
    void save_layout();
    void select(const Target& target, Origin origin);
    void files_changed();
    void content_changed();
    void focus(std::int64_t id);
    void busy_changed(bool busy);
    void update_busy();
    void offer_linked_files(const wq::LinkedFiles& linked);
    void update_title();
    void update_status();
    void update_actions();
    void open_sound_folder();
    void add_banks();
    void add_folders();
    bool close_all();
    void find_in_explorer();
    void save();
    void show_converter();
    void create_language_menu(QMenu* settings_menu);
    void create_voice_toolbar();
    void update_voice_language();
    void change_language(const QString& code);
    void restart();
    void show_name_bases();
    void show_event_search();

    Session* session_ = nullptr;
    bool selecting_ = false;  // in select(): the views are being filled
    Playback* playback_ = nullptr;
    ExplorerView* explorer_ = nullptr;
    EventsList* events_ = nullptr;
    PropertyEditor* properties_ = nullptr;
    ContentsView* contents_ = nullptr;
    ChangesView* changes_ = nullptr;
    LogView* log_ = nullptr;
    Transport* transport_ = nullptr;

    QDockWidget* explorer_dock_ = nullptr;
    QDockWidget* events_dock_ = nullptr;
    QDockWidget* notes_dock_ = nullptr;  // the changes and the log
    QTabBar* notes_tabs_ = nullptr;
    QStackedWidget* notes_pages_ = nullptr;
    QSplitter* center_ = nullptr;  // the property editor over the contents
    QDockWidget* transport_dock_ = nullptr;

    QLabel* status_ = nullptr;
    QLabel* coverage_ = nullptr;
    QLabel* busy_label_ = nullptr;
    BusyBar* busy_bar_ = nullptr;
    QTimer* mixing_delay_ = nullptr;  // a short mix shows no bar
    QToolButton* problems_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    QToolBar* voice_toolbar_ = nullptr;
    QToolButton* voice_button_ = nullptr;  // the voice language in use, opens the list
    QTimer* layout_timer_ = nullptr;  // the layout is kept a moment after it changes

    QAction* open_folder_action_ = nullptr;
    QAction* add_banks_action_ = nullptr;
    QAction* add_folders_action_ = nullptr;
    QAction* save_action_ = nullptr;
    QAction* close_selected_action_ = nullptr;
    QAction* close_all_action_ = nullptr;
    QAction* extract_action_ = nullptr;
    QAction* batch_replace_action_ = nullptr;
    QAction* undo_action_ = nullptr;
    QAction* redo_action_ = nullptr;
    QAction* find_action_ = nullptr;
    QAction* event_search_action_ = nullptr;
    QAction* dump_action_ = nullptr;
    QAction* converter_action_ = nullptr;
    QPointer<SoundConverter> converter_;
    QAction* name_bases_action_ = nullptr;
    QPointer<NameBasesDialog> name_bases_;
    QPointer<EventSearchDialog> event_search_;  // kept: it keeps the index of its folder
};

}  // namespace wq::gui
