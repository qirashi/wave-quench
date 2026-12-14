#include "property_editor.h"

#include "blocks.h"
#include "gui_text.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "value_table.h"

#include "core/bank_view.h"
#include "core/decision_tree.h"
#include "core/music_edit.h"
#include "core/music_sync.h"
#include "core/rtpc.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QMenu>
#include <QMessageBox>
#include <QObject>
#include <QStringList>

#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

// The music tab of a music switch or playlist container: its transition
// rules (where the music leaves what plays and how the destination comes
// in) and the decision tree of a switch (what each combination of values
// plays), the values edited in place. Rules are copied and removed, paths
// added, moved to other values and removed from the context menu: those
// edits parse the bank again.

namespace wq::gui {
namespace {

constexpr std::int64_t kAny = -1;                // a source or destination of a rule: any object
constexpr std::int64_t kAnyStored = 0xFFFFFFFF;  // the same as the bank keeps it
constexpr int kRuleRole = Qt::UserRole + 3;      // a rule row: its index + 1
constexpr int kPathRole = Qt::UserRole + 4;      // a path row: its index + 1
constexpr int kTreeRole = Qt::UserRole + 5;      // the tree title: true

const wq::ValueSpec& flag_spec() {
    static const wq::ValueSpec spec{wq::Editor::Flag};
    return spec;
}

// Objects to choose from, after some fixed choices, kept as long as the table.
class ObjectChoices final : public QObject {
public:
    ObjectChoices(const std::vector<std::pair<std::int64_t, QString>>& first,
                  const std::vector<const wwiser::Object*>& objects, QObject* parent)
        : QObject(parent) {
        for (const auto& [value, name] : first) {
            add(value, name);
        }
        for (const auto* object : objects) {
            if (const auto id = wwiser::Hierarchy::id(*object)) {
                add(*id, object_title(*object));
            }
        }
        spec_ = {wq::Editor::Choice, std::nullopt, choices_};
    }

    const wq::ValueSpec* spec() const { return &spec_; }

private:
    void add(std::int64_t value, const QString& name) {
        names_.push_back(name.toStdString());
        choices_.push_back({value, names_.back()});
    }

    std::deque<std::string> names_;  // a deque keeps the names in place for the choices
    std::vector<wq::Choice> choices_;
    wq::ValueSpec spec_;
};

// The objects below the container, nearest first.
std::vector<const wwiser::Object*> descendants(const wwiser::Hierarchy& hierarchy, const wwiser::Object& container) {
    std::vector<const wwiser::Object*> found;
    for (const auto* child : hierarchy.children(container)) {
        found.push_back(child);
    }
    for (std::size_t i = 0; i < found.size() && found.size() < 4096; ++i) {  // grows while walked
        for (const auto* child : hierarchy.children(*found[i])) {
            if (std::ranges::find(found, child) == found.end()) {
                found.push_back(child);
            }
        }
    }
    return found;
}

// A value of a decision tree level: "any" or its name.
QString key_text(const wwiser::Names* names, std::int64_t key) {
    return key == 0 ? tx(Text::PropsMusicTreeAny) : named_id(names, key);
}

// "any", then the known values of the group, and `current` if it isn't one of them.
QComboBox* key_box(const wwiser::Names* names, const std::vector<std::int64_t>& values, std::int64_t current) {
    auto* box = new QComboBox;
    box->addItem(key_text(names, 0), QVariant::fromValue(qlonglong{0}));
    for (const auto value : values) {
        box->addItem(key_text(names, value), QVariant::fromValue(static_cast<qlonglong>(value)));
    }
    if (current != 0 && std::ranges::find(values, current) == values.end()) {
        box->addItem(key_text(names, current), QVariant::fromValue(static_cast<qlonglong>(current)));
    }
    box->setCurrentIndex(box->findData(QVariant::fromValue(static_cast<qlonglong>(current))));
    return box;
}

bool has_path(const wq::DecisionTree& tree, const std::vector<std::int64_t>& keys) {
    return std::ranges::any_of(wq::decision_paths(tree),
                               [&](const wq::DecisionPath& path) { return path.keys == keys; });
}

void add_field(ValueTable& table, QTreeWidgetItem* parent, const QString& label, const wq::NodeView& node,
               std::string_view name, const wq::ValueSpec* spec = nullptr) {
    if (const auto field = node.value(name)) {
        auto* row = table.add_row(parent, label, qs(name));
        table.set_field(row, 1, field, spec);
    }
}

// A fade of a rule or a transition segment (AkMusicFade): time, curve, offset.
void add_fade(ValueTable& table, QTreeWidgetItem* parent, const QString& time_label, const wq::NodeView& fade) {
    add_field(table, parent, time_label, fade, "transitionTime");
    add_field(table, parent, tx(Text::PropsMusicFadeCurve), fade, "eFadeCurve", &wq::curve_shape_spec());
    add_field(table, parent, tx(Text::PropsMusicFadeOffsetMs), fade, "iFadeOffset");
}

}  // namespace

QWidget* PropertyEditor::music_page(const wwiser::Object& container) {
    auto* table = new ValueTable(session_, {tx(Text::PropsColumnParameter), tx(Text::PropsColumnValue)},
                                 QStringLiteral("music-table"), this);
    add_tree_rows(*table, container);
    add_rule_rows(*table, container);
    table->finish();
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table, &QWidget::customContextMenuRequested, this,
            [this, table, &container](const QPoint& at) { music_menu(*table, container, at); });
    return list_block(table, this);
}

// The edit runs after the menu or the list that asked for it is gone: it
// parses the bank again and rebuilds this editor.
void PropertyEditor::music_menu(ValueTable& table, const wwiser::Object& container, const QPoint& at) {
    QTreeWidgetItem* row = table.itemAt(at);
    while (row && !row->data(0, kRuleRole).isValid() && !row->data(0, kPathRole).isValid() &&
           !row->data(0, kTreeRole).isValid()) {
        row = row->parent();
    }
    if (!row) {
        return;
    }
    QMenu menu(&table);
    const auto later = [this](auto edit) { QMetaObject::invokeMethod(this, edit, Qt::QueuedConnection); };
    const auto* object = &container;
    if (const QVariant rule = row->data(0, kRuleRole); rule.isValid()) {
        const auto index = static_cast<std::size_t>(rule.toLongLong() - 1);
        menu.addAction(tx(Text::PropsMusicCopyRule),
                       [=, this] { later([=, this] { show_edit_error(session_.copy_music_rule(*object, index)); }); });
        menu.addAction(tx(Text::PropsMusicRemoveRule), [=, this] {
            later([=, this] { show_edit_error(session_.remove_music_rule(*object, index)); });
        });
    }
    const wq::DecisionTree tree = container.name() == "CAkMusicSwitchCntr"
                                      ? wq::read_decision_tree(wq::initial_values(container))
                                      : wq::DecisionTree{};
    if (const QVariant path = row->data(0, kPathRole); path.isValid()) {
        const auto paths = wq::decision_paths(tree);
        const auto index = static_cast<std::size_t>(path.toLongLong() - 1);
        if (index < paths.size()) {
            const auto keys = paths[index].keys;
            menu.addAction(tx(Text::PropsMusicRemovePath), [=, this] {
                later([=, this] { show_edit_error(session_.remove_music_path(*object, keys)); });
            });
        }
    }
    if (!tree.arguments.empty() && (row->data(0, kPathRole).isValid() || row->data(0, kTreeRole).isValid())) {
        menu.addAction(tx(Text::PropsMusicAddPath), [=, this] { later([=, this] { add_music_path(*object); }); });
    }
    if (!menu.isEmpty()) {
        menu.exec(table.viewport()->mapToGlobal(at));
    }
}

void PropertyEditor::show_edit_error(const std::optional<QString>& error) {
    if (error) {
        QMessageBox::warning(this, tx(Text::PropsTabMusic), *error);
    }
}

// A dialog for the values of the new path, a value per argument, and what it plays.
void PropertyEditor::add_music_path(const wwiser::Object& container) {
    const auto& workspace = session_.workspace();
    const auto* names = workspace.names();
    const wq::DecisionTree tree = wq::read_decision_tree(wq::initial_values(container));
    QDialog dialog(this);
    const auto title = tx(Text::PropsMusicAddPathTitle);
    dialog.setWindowTitle(title);
    auto* form = new QFormLayout(&dialog);
    std::vector<QComboBox*> keys;
    for (const wq::DecisionArgument& argument : tree.arguments) {
        auto* box = key_box(names, wq::known_group_values(workspace.hierarchy(), argument.group_id), 0);
        form->addRow(named_id(names, argument.group_id), box);
        keys.push_back(box);
    }
    auto* plays = new QComboBox;
    for (const auto* child : workspace.hierarchy().children(container)) {
        if (const auto id = wwiser::Hierarchy::id(*child)) {
            plays->addItem(object_icon(*child), object_title(*child), QVariant::fromValue(static_cast<qlonglong>(*id)));
        }
    }
    add_localized_row(*form, Text::PropsMusicPlays, plays);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted || plays->count() == 0) {
        return;
    }
    std::vector<std::int64_t> path;
    for (const auto* box : keys) {
        path.push_back(box->currentData().toLongLong());
    }
    if (has_path(tree, path)) {
        QMessageBox::warning(this, title, tx(Text::PropsMusicPathExists));
        return;
    }
    show_edit_error(session_.add_music_path(container, path, plays->currentData().toLongLong()));
}

// "Any", "Nothing", or the objects by name.
QString PropertyEditor::rule_ends(const wwiser::Object& container, const std::vector<std::int64_t>& ids) const {
    const auto& hierarchy = session_.workspace().hierarchy();
    QStringList names;
    for (const auto id : ids) {
        if (id == kAny || id == kAnyStored) {
            names << tx(Text::PropsMusicAny);
        } else if (id == 0) {
            names << tx(Text::PropsMusicNothing);
        } else if (const auto* object = hierarchy.object(id, container)) {
            names << object_title(*object);
        } else {
            names << named_id(session_.workspace().names(), id);
        }
    }
    return names.join(QStringLiteral(", "));
}

// Each rule as Wwise lists it, "source → destination", with what happens
// on both sides and the transition segment between them.
void PropertyEditor::add_rule_rows(ValueTable& table, const wwiser::Object& container) {
    const auto* params = wwiser::find_object(container, "MusicTransNodeParams");
    const auto rules = params ? wq::NodeView(params).list("pRules").items() : std::vector<wq::NodeView>{};
    if (rules.empty()) {
        return;
    }
    auto* title = table.add_group(tx(Text::PropsMusicRules));
    auto* hint = table.add_row(title, tx(Text::PropsMusicRulesHint));
    hint->setFirstColumnSpanned(true);
    for (std::size_t index = 0; index < rules.size(); ++index) {
        const wq::NodeView& rule = rules[index];
        auto* row = table.add_row(title, QStringLiteral("%1 → %2").arg(rule_ends(container, rule.integers("srcID")),
                                                                       rule_ends(container, rule.integers("dstID"))));
        row->setFirstColumnSpanned(true);
        row->setExpanded(false);
        row->setData(0, kRuleRole, QVariant::fromValue(static_cast<qlonglong>(index + 1)));
        add_rule_ends(table, row, container, rule);

        const wq::NodeView source = rule.object("AkMusicTransSrcRule");
        auto* exit = table.add_row(row, tx(Text::PropsMusicSource));
        exit->setExpanded(true);
        add_field(table, exit, tx(Text::PropsMusicSync), source, "eSyncType", &wq::sync_type_spec());
        add_fade(table, exit, tx(Text::PropsMusicFadeOutMs), source);
        add_field(table, exit, tx(Text::PropsMusicPostExit), source, "bPlayPostExit", &flag_spec());

        const wq::NodeView destination = rule.object("AkMusicTransDstRule");
        auto* entry = table.add_row(row, tx(Text::PropsMusicDestination));
        entry->setExpanded(true);
        add_field(table, entry, tx(Text::PropsMusicEntry), destination, "eEntryType", &wq::entry_type_spec());
        add_fade(table, entry, tx(Text::PropsMusicFadeInMs), destination);
        add_field(table, entry, tx(Text::PropsMusicPreEntry), destination, "bPlayPreEntry", &flag_spec());

        const wq::NodeView bridge = rule.object("AkMusicTransitionObject");
        const auto segment = bridge.integer_or("segmentID", 0);
        if (!bridge || segment == 0) {
            continue;
        }
        auto* through = table.add_row(row, tx(Text::PropsMusicTransitionSegment));
        through->setExpanded(true);
        std::vector<const wwiser::Object*> segments;
        for (const auto* object : descendants(session_.workspace().hierarchy(), container)) {
            if (object->name() == "CAkMusicSegment") {
                segments.push_back(object);
            }
        }
        const auto* choices = new ObjectChoices({}, segments, &table);
        auto* segment_row = table.add_row(through, tx(Text::PropsMusicSegment));
        if (const auto* field = bridge.field("segmentID")) {
            table.set_field(segment_row, 1, *field, choices->spec());
        } else {
            table.set_text(segment_row, 1, rule_ends(container, {segment}));
        }
        add_fade(table, through, tx(Text::PropsMusicFadeInMs), bridge.object("fadeInParams"));
        add_fade(table, through, tx(Text::PropsMusicFadeOutMs), bridge.object("fadeOutParams"));
        add_field(table, through, tx(Text::PropsMusicPreEntry), bridge, "bPlayPreEntry", &flag_spec());
        add_field(table, through, tx(Text::PropsMusicPostExit), bridge, "bPlayPostExit", &flag_spec());
    }
}

// The sources and destinations of a rule, each chosen from "any",
// "nothing" and the objects below the container.
void PropertyEditor::add_rule_ends(ValueTable& table, QTreeWidgetItem* rule_row, const wwiser::Object& container,
                                   const wq::NodeView& rule) {
    const auto* choices = new ObjectChoices({{kAnyStored, tx(Text::PropsMusicAny)}, {0, tx(Text::PropsMusicNothing)}},
                                            descendants(session_.workspace().hierarchy(), container), &table);
    for (const auto& [name, label] :
         {std::pair{"srcID", Text::PropsMusicRuleSource}, std::pair{"dstID", Text::PropsMusicRuleDestination}}) {
        for (int nth = 0; const auto* field = rule.field(name, nth); ++nth) {
            table.set_field(table.add_row(rule_row, tx(label), qs(name)), 1, *field, choices->spec());
        }
    }
}

// A row per level of the path with the value it takes there; another value
// moves the path (with what it plays) there.
void PropertyEditor::add_path_keys(ValueTable& table, QTreeWidgetItem* path_row, const wwiser::Object& container,
                                   const std::shared_ptr<const wq::DecisionTree>& tree, const GroupValues& values,
                                   const std::vector<std::int64_t>& keys) {
    const auto* names = session_.workspace().names();
    for (std::size_t level = 0; level < keys.size() && level < tree->arguments.size(); ++level) {
        const auto group = tree->arguments[level].group_id;
        auto* row = table.add_row(path_row, named_id(names, group));
        auto* box = key_box(names, values.at(group), keys[level]);
        table.setItemWidget(row, 1, box);
        const auto* object = &container;
        connect(box, &QComboBox::activated, this, [this, box, object, keys, level, tree](int) {
            auto moved = keys;
            moved[level] = box->currentData().toLongLong();
            if (moved == keys) {
                return;
            }
            if (has_path(*tree, moved)) {
                QMessageBox::warning(this, tx(Text::PropsTabMusic), tx(Text::PropsMusicPathExists));
                box->setCurrentIndex(box->findData(QVariant::fromValue(static_cast<qlonglong>(keys[level]))));
                return;
            }
            QMetaObject::invokeMethod(
                this, [this, object, keys, moved] { show_edit_error(session_.move_music_path(*object, keys, moved)); },
                Qt::QueuedConnection);
        });
    }
}

// Each path of the decision tree: the values on the way, and the child
// that plays (weight and probability in weighted mode).
void PropertyEditor::add_tree_rows(ValueTable& table, const wwiser::Object& container) {
    if (container.name() != "CAkMusicSwitchCntr") {
        return;
    }
    const auto shared = std::make_shared<const wq::DecisionTree>(wq::read_decision_tree(wq::initial_values(container)));
    const wq::DecisionTree& tree = *shared;
    const auto paths = wq::decision_paths(tree);
    if (paths.empty() && tree.arguments.empty()) {
        return;
    }
    const auto& workspace = session_.workspace();
    GroupValues group_values;
    for (const wq::DecisionArgument& argument : tree.arguments) {
        if (!group_values.contains(argument.group_id)) {
            group_values[argument.group_id] = wq::known_group_values(workspace.hierarchy(), argument.group_id);
        }
    }
    const auto* children =
        new ObjectChoices({{0, tx(Text::PropsMusicNothing)}}, workspace.hierarchy().children(container), &table);
    auto* title = table.add_group(tx(Text::PropsMusicTree));
    title->setData(0, kTreeRole, true);
    auto* hint = table.add_row(title, tx(Text::PropsMusicTreeHint));
    hint->setFirstColumnSpanned(true);
    for (std::size_t index = 0; index < paths.size(); ++index) {
        const wq::DecisionPath& path = paths[index];
        QStringList values;
        for (std::size_t level = 0; level < path.keys.size() && level < tree.arguments.size(); ++level) {
            values << QStringLiteral("%1 = %2").arg(named_id(workspace.names(), tree.arguments[level].group_id),
                                                    key_text(workspace.names(), path.keys[level]));
        }
        auto* row = table.add_row(title, values.join(QStringLiteral(" · ")));
        row->setData(0, kPathRole, QVariant::fromValue(static_cast<qlonglong>(index + 1)));
        add_path_keys(table, row, container, shared, group_values, path.keys);
        const wq::DecisionNode* leaf = path.leaf;
        if (leaf && leaf->audio_node_field) {
            table.set_field(row, 1, *leaf->audio_node_field, children->spec());
        } else {
            table.set_text(row, 1, rule_ends(container, {path.audio_node_id}), true);
        }
        if (tree.mode == 1 && leaf) {
            if (leaf->weight_field) {
                table.set_field(table.add_row(row, tx(Text::PropsMusicTreeWeight)), 1, *leaf->weight_field);
            }
            if (leaf->probability_field) {
                table.set_field(table.add_row(row, tx(Text::PropsMusicTreeProbability)), 1, *leaf->probability_field);
            }
        }
    }
}

}  // namespace wq::gui
