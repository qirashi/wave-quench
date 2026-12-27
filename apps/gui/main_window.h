#pragma once

#include "target.h"

#include "i18n/texts.h"

#include <QList>
#include <QMainWindow>
#include <QPointer>

#include <vector>

class QAction;
class QComboBox;
class QDockWidget;
class QKeyEvent;
class QLabel;
class QMenu;
class QMenuBar;
class QTabBar;
class QTimer;
class QToolBar;
class QToolButton;

// The window: the property editor and the contents in
// the middle; around them widgets that can be moved, put in tabs, floated and
// closed: the explorer and the events on the left, the export and the
// player on the right. The title bar with the menus, the tool bar
// and the status bar are Texture Core's.

namespace wq {
struct LinkedFiles;
}  // namespace wq

namespace wq::gui {

class BusyBar;
class ChangesView;
class ContentsView;
class EventsList;
class SearchView;
class ExplorerView;
class LogView;
class Playback;
class ProblemsView;
class PropertyEditor;
class BankReparse;
class Session;
class EventSearchDialog;
class NameBasesDialog;
class XorpadBasesDialog;
class XorpadToolDialog;
class SoundConverter;
class Transport;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void open(const QStringList& paths);
    QMenu* createPopupMenu() override;

protected:
    void changeEvent(QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Where a selection comes from: the contents keep their rows when one of
    // them is selected; a link also shows the object in the explorer.
    enum class Origin { Explorer, Events, Contents, Link };
    Origin selection_origin_ = Origin::Explorer;
    Origin contents_origin_ = Origin::Explorer;
    const wwiser::Object* contents_event_ = nullptr;

    void create_actions();
    void create_menus(QMenuBar* menu_bar);
    void create_file_menu(QMenuBar* menu_bar);
    void create_edit_menu(QMenuBar* menu_bar);
    void create_view_menu(QMenuBar* menu_bar);
    void populate_view_menu(QMenu& menu) const;
    void create_settings_menu(QMenuBar* menu_bar);
    void show_preferences();
    void create_toolbar();
    void create_status_bar();
    void create_docks();
    QDockWidget* add_dock(QMainWindow* host, const QString& name, i18n::Text title, const QString& icon,
                          QWidget* content, QList<QWidget*> title_widgets = {});
    QDockWidget* add_export_dock();
    void show_export_dock(int page);
    void default_layout();
    void resize_default_docks();
    void watch_layout();
    void save_layout();
    void select(const Target& target, Origin origin);
    struct NavigationEntry {
        Target target;
        Target contents;
        Origin origin;
        Origin contents_origin;
        const wwiser::Object* contents_event;
        QString title;
        bool operator==(const NavigationEntry& other) const {
            return target == other.target && contents == other.contents && origin == other.origin &&
                   contents_origin == other.contents_origin && contents_event == other.contents_event;
        }
    };
    void remember_navigation(const Target& target);
    void navigate_history(int step);
    void update_navigation_actions();
    std::vector<NavigationEntry> navigation_;
    std::size_t navigation_index_ = 0;
    void files_changed();
    void property_structure_changed(const BankReparse& banks);
    void voice_language_changed();
    void refresh_content(bool language_changed = false);
    void focus(std::int64_t id);
    void busy_changed(bool busy);
    void update_busy();
    void update_problems();
    void offer_linked_files(const wq::LinkedFiles& linked);
    void update_title();
    void update_status();
    void update_actions();
    void open_sound_folder();
    void open_sound_folder(const QString& folder);
    void open_recent(const QString& path);
    void remember_current_project();
    void save_project_file(const QString& file);
    void add_banks();
    void add_folders();
    bool close_all();
    // False if the user keeps the edits not saved in the mod project.
    bool may_drop_edits(i18n::Text title, i18n::Text question);
    void find_in_explorer();
    void show_field_search();
    void open_mod_project();
    void open_mod_project_file(const QString& file);
    void save();
    void save_as();
    void show_converter();
    void create_voice_toolbar();
    void update_voice_language();
    void change_language(const QString& code);
    void show_name_bases();
    void show_xorpad_bases();
    void show_xorpad_tool();
    void show_event_search();
    bool space_plays(QObject* receiver, const QKeyEvent& key);

    Session* session_ = nullptr;
    bool opening_project_ = false;
    bool selecting_ = false;  // in select(): the views are being filled
    Playback* playback_ = nullptr;
    ExplorerView* explorer_ = nullptr;
    EventsList* events_ = nullptr;
    SearchView* search_ = nullptr;
    PropertyEditor* properties_ = nullptr;
    ContentsView* contents_ = nullptr;
    ChangesView* changes_ = nullptr;
    LogView* log_ = nullptr;
    ProblemsView* load_problems_ = nullptr;
    Transport* player_ = nullptr;

    QMainWindow* center_ = nullptr;
    QDockWidget* explorer_dock_ = nullptr;
    QDockWidget* events_dock_ = nullptr;
    QDockWidget* search_dock_ = nullptr;
    QDockWidget* properties_dock_ = nullptr;
    QDockWidget* contents_dock_ = nullptr;
    QDockWidget* export_dock_ = nullptr;
    QTabBar* export_tabs_ = nullptr;
    QDockWidget* player_dock_ = nullptr;

    QLabel* status_ = nullptr;
    QLabel* coverage_ = nullptr;
    QLabel* xorpad_label_ = nullptr;
    QLabel* busy_label_ = nullptr;
    BusyBar* busy_bar_ = nullptr;
    QTimer* mixing_delay_ = nullptr;  // a short mix shows no bar
    QToolButton* problems_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    QToolBar* voice_toolbar_ = nullptr;
    QComboBox* voice_picker_ = nullptr;
    QTimer* layout_timer_ = nullptr;  // the layout is kept a moment after it changes

    QAction* open_folder_action_ = nullptr;
    QAction* add_banks_action_ = nullptr;
    QAction* add_folders_action_ = nullptr;
    QAction* open_mod_project_action_ = nullptr;
    QAction* save_action_ = nullptr;
    QAction* save_as_action_ = nullptr;
    QAction* close_selected_action_ = nullptr;
    QAction* close_all_action_ = nullptr;
    QAction* extract_action_ = nullptr;
    QAction* batch_replace_action_ = nullptr;
    QAction* back_action_ = nullptr;
    QAction* forward_action_ = nullptr;
    QAction* undo_action_ = nullptr;
    QAction* redo_action_ = nullptr;
    QAction* find_action_ = nullptr;
    QAction* field_search_action_ = nullptr;
    QAction* event_search_action_ = nullptr;
    QAction* export_xorpad_action_ = nullptr;
    QAction* dump_action_ = nullptr;
    QAction* converter_action_ = nullptr;
    QPointer<SoundConverter> converter_;
    QAction* name_bases_action_ = nullptr;
    QPointer<NameBasesDialog> name_bases_;
    QAction* xorpad_bases_action_ = nullptr;
    QPointer<XorpadBasesDialog> xorpad_bases_;
    QAction* xorpad_tool_action_ = nullptr;
    QPointer<XorpadToolDialog> xorpad_tool_;
    QPointer<EventSearchDialog> event_search_;  // kept: it keeps the index of its folder
};

}  // namespace wq::gui
