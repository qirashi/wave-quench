#pragma once

#include "curve_graph.h"
#include "target.h"

#include "core/decision_tree.h"
#include "core/variants.h"

#include <QString>
#include <QStringList>
#include <QWidget>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace wq {
struct ObjectParam;
struct ReflectCurve;
}

class QAction;
class QAbstractScrollArea;
class QHBoxLayout;
class QLabel;
class QMenu;
class QPoint;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace wq::gui {

class BankReparse;

class FieldsView;
class Inspector;
class PageStack;
class Session;
class ValueTable;

class PropertyEditor final : public QWidget {
    Q_OBJECT

public:
    PropertyEditor(Session& session, const QList<QAction*>& welcome_actions, QWidget* parent = nullptr);

    void show_target(const Target& target);
    const Target& target() const { return target_; }
    QList<QWidget*> title_widgets(QAction* back, QAction* forward);
    void set_breadcrumbs_visible(bool visible);
    QString navigation_title() const;
    void set_breadcrumbs(QStringList titles, bool enabled);
    void rebuild();  // files changed: nothing selected
    void rebind(const BankReparse& banks);
    void refresh();  // edits: the same thing again
    // The pages are being switched: a selection made meanwhile was set off
    // by it (a list given the focus chose a row), not by the user.
    bool switching() const;

signals:
    void history_requested(int step);
    void navigate(const Target& target);
    void play_requested(const Target& target);
    void impulse_requested(const wwiser::Object& effect, std::int64_t media);
    void problems_requested();

private:
    QWidget* make_header();
    void reset();
    bool eventFilter(QObject* watched, QEvent* event) override;
    void render_breadcrumbs();

    void set_header(const QIcon& icon, const QString& title, const QString& subtitle);
    // " · language ru" for a bank of a voice language, else empty.
    QString language_suffix(const wwiser::Root& bank) const;
    QPushButton* add_button(const QString& icon, const QString& text);
    Inspector* add_general_page();
    Inspector* add_inspector_page(const QString& title);
    QAbstractScrollArea* current_scroll() const;  // of the page shown
    void add_fields_page(const wwiser::Node& root);

    void show_empty(const QString& text);
    void show_session_overview();
    void show_object(const wwiser::Object& object);
    void show_media(const Target& target);
    void show_bank(const wwiser::Root& bank);
    void show_category(const Target& target);
    void show_media_list(const Target& target);
    void show_package(std::size_t package);
    void show_entry(const Target& target);

    void add_object_rows(Inspector& page, const wwiser::Object& object);
    void add_props(Inspector& page, const wwiser::Object& object);
    void add_kind_rows(Inspector& page, const wwiser::Object& object);
    void add_music_rows(Inspector& page, const wwiser::Object& object);
    // property_editor_params.cpp
    QWidget* params_page(const wwiser::Object& object);
    QWidget* compact_params_page(const wwiser::Object& object);
    void add_compact_param(Inspector& page, const wwiser::Object& object, const wq::ObjectParam& param);
    void show_property_menu(QWidget& source, const QPoint& at, const wwiser::Object& object,
                            const wq::ObjectParam& param);
    void add_param_pages(const wwiser::Object& object);
    enum class SyncPage { Rtpc, States };
    QWidget* game_sync_page(const wwiser::Object& object, SyncPage page);
    QWidget* plugin_page(const wwiser::Object& fx);
    std::vector<CurveEntry> add_reflect_rows(ValueTable& table, const wwiser::Object& fx,
                                             std::vector<wq::ReflectCurve> curves);
    void add_state_rows(ValueTable& table, const wwiser::Object& object);
    // The curves of the rows added, for the graph.
    std::vector<CurveEntry> add_rtpc_rows(ValueTable& table, const wwiser::Object& object);
    // property_editor_blend.cpp: the tracks of a blend container, their
    // crossfades as curves; the menu adds children to a track and removes them.
    QWidget* blend_page(const wwiser::Object& container);
    void blend_menu(ValueTable& table, const wwiser::Object& container, const QPoint& at);
    // property_editor_music.cpp
    QWidget* music_page(const wwiser::Object& container);
    void add_rule_rows(ValueTable& table, const wwiser::Object& container);
    void add_tree_rows(ValueTable& table, const wwiser::Object& container);
    QString rule_ends(const wwiser::Object& container, const std::vector<std::int64_t>& ids) const;
    void add_rule_ends(ValueTable& table, QTreeWidgetItem* rule_row, const wwiser::Object& container,
                       const wq::NodeView& rule);
    // The values each group of a tree can take, by group id.
    using GroupValues = std::map<std::int64_t, std::vector<std::int64_t>>;
    void add_path_keys(ValueTable& table, QTreeWidgetItem* path_row, const wwiser::Object& container,
                       const std::shared_ptr<const wq::DecisionTree>& tree, const GroupValues& values,
                       const std::vector<std::int64_t>& keys);
    void music_menu(ValueTable& table, const wwiser::Object& container, const QPoint& at);
    void add_music_path(const wwiser::Object& container);
    void show_edit_error(const std::optional<QString>& error);
    // property_editor_switches.cpp
    QWidget* switch_children_page(const wwiser::Object& container);
    QWidget* report_switches_page(const wwiser::Object& event);
    void add_object_actions(const wwiser::Object& object, const std::vector<std::int64_t>& media);
    void add_structure_actions(QMenu& menu, const wwiser::Object& object);
    void add_replace_actions(QMenu& menu, std::int64_t media, const wwiser::Root& bank);
    QString child_label(const wwiser::Object& child) const;
    void add_switch_rows(Inspector& page, const wwiser::Object& container);
    void add_variant_rows(Inspector& page, const wwiser::Object& container);
    QWidget* weight_editor(const wwiser::Object& container, const wwiser::Object& variant,
                           const wq::PlaylistWeight& weight, double total);
    void add_media_rows(Inspector& page, const std::vector<std::int64_t>& media, const wwiser::Object& object);
    QWidget* effect_link(const wwiser::Object& effect);
    void add_field_row(Inspector& page, const QString& label, const wwiser::Object& object, std::string_view name);
    QWidget* field_editor(const wwiser::FieldRef& field);
    QWidget* link(const wwiser::Object& object);
    QWidget* playable_link(const wwiser::Object& object, QWidget* contents = nullptr);
    // `bank`: the one it is shown from (Target::of_media).
    QWidget* media_link(std::int64_t id, const wwiser::Root* bank);
    QWidget* bank_link(const wwiser::Root& bank);
    QWidget* package_link(std::size_t package);
    QWidget* actions_page(const wwiser::Object& event);
    QWidget* used_in_page(const std::vector<const wwiser::Object*>& objects);
    // The list in its block; a double click opens the object of a row.
    QWidget* object_list_page(QTreeWidget* list);

    Session& session_;
    Target target_;
    QStringList breadcrumb_titles_;
    bool breadcrumbs_enabled_ = false;
    QLabel* breadcrumbs_ = nullptr;

    QWidget* header_ = nullptr;
    QWidget* welcome_ = nullptr;
    QLabel* icon_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* subtitle_ = nullptr;
    QHBoxLayout* buttons_ = nullptr;
    // Pages made when their tab is first shown look for what they list in
    // all the open files ("Used in", "Game sync").
    PageStack* pages_ = nullptr;
    FieldsView* fields_ = nullptr;
    QString chosen_tab_;        // the tab the user chose last, kept between selections
    CurveChoice rtpc_choice_;   // on the Game sync page
    CurveChoice reflect_choice_;  // on the plugin page
    CurveChoice blend_choice_;  // on the crossfades page
    std::vector<std::shared_ptr<const wwiser::Root>> pinned_roots_;
    bool show_pending_ = false;
    bool refresh_pending_ = false;
};

}  // namespace wq::gui
