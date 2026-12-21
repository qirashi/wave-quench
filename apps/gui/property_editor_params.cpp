#include "property_editor.h"

#include "blocks.h"
#include "bus_picker.h"
#include "curve_graph.h"
#include "gui_text.h"
#include "inspector.h"
#include "object_kinds.h"
#include "page_stack.h"
#include "param_names.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "value_table.h"

#include "icons/icons.h"

#include "core/bank_view.h"
#include "core/effects.h"
#include "core/field_path.h"
#include "core/music.h"
#include "core/object_params.h"
#include "core/prop_edit.h"
#include "core/rtpc.h"
#include "core/states.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace wq::gui {

namespace {

enum class ParamCategory { General, Positioning, Conversion, Effects, Optimization, Count };

ParamCategory category_of(const wq::ObjectParam& param) {
    using Group = wq::ParamGroup;
    switch (param.group) {
        case Group::Conversion:
        case Group::Streaming: return ParamCategory::Conversion;
        case Group::Positioning: return ParamCategory::Positioning;
        case Group::Optimization: return ParamCategory::Optimization;
        case Group::Routing:
            if (param.name == "bIsOverrideParentFX" || param.name == "uNumFx" || param.name.starts_with("Bypass")) {
                return ParamCategory::Effects;
            }
            break;
        default: break;
    }
    return ParamCategory::General;
}

QString parameter_label(const wq::ObjectParam& param) {
    const auto label = param_label(param.name);
    if (param.nth == 0) {
        return label;
    }
    return label.contains(QLatin1String("%1")) ? label.arg(param.nth)
                                               : QStringLiteral("%1 %2").arg(label).arg(param.nth);
}

bool property_changed(const wq::Workspace& workspace, const wwiser::Object& object, const wq::ObjectParam& param,
                      wq::StructureEdit edit) {
    return param.property && workspace.has_property_edit(object, param.info ? param.info->name : param.name, edit);
}

QTreeWidgetItem* add_table_param(ValueTable& table, QTreeWidgetItem* group, const Session& session,
                                 const wwiser::Object& object, const wq::ObjectParam& param) {
    auto* row = table.add_row(group, parameter_label(param), qs(param.name));
    if (param.value) {
        table.set_field(row, 1, param.value, param.info ? &param.info->edit : nullptr);
    } else if (param.fallback && param.info) {
        table.set_missing_property(row, 1, object, *param.info, *param.fallback);
    }
    const auto value_edit = param.value ? wq::StructureEdit::PropAdded : wq::StructureEdit::PropRemoved;
    if (property_changed(session.workspace(), object, param, value_edit)) {
        table.mark_modified(*row, 1);
    }
    if (param.min && param.max) {
        table.set_field(row, 2, *param.min);
        table.set_field(row, 3, *param.max);
        if (property_changed(session.workspace(), object, param, wq::StructureEdit::RangeAdded)) {
            table.mark_modified(*row, 2);
            table.mark_modified(*row, 3);
        }
    } else if (param.property && param.info && param.info->ranged) {
        table.set_missing_property(row, 2, object, *param.info, 0, MissingPart::RangeMin);
        table.set_missing_property(row, 3, object, *param.info, 0, MissingPart::RangeMax);
    }
    return row;
}

bool can_remove_property(const wwiser::Object& object, const wq::ObjectParam& param) {
    return param.property && param.info && param.value && wq::value_bundle(object) &&
           wq::property_id(object, param.name).has_value();
}

}  // namespace

void PropertyEditor::show_property_menu(QWidget& source, const QPoint& at, const wwiser::Object& object,
                                        const wq::ObjectParam& param) {
    const auto bank_index = session_.workspace().bank_index(object.root());
    const auto object_id = wwiser::Hierarchy::id(object);
    if (!bank_index || !object_id) {
        return;
    }
    const std::string bank_file = object.root().filename();
    const std::string prop_name(param.name);
    const std::optional<wwiser::FieldValue> reset_value =
        param.fallback && param.info ? std::optional(wq::property_value(*param.info, *param.fallback)) : std::nullopt;
    const std::optional<wq::FieldPath> field_path =
        param.value ? std::optional(wq::field_path_of(param.value)) : std::nullopt;

    auto* input = qobject_cast<QLineEdit*>(&source);
    std::unique_ptr<QMenu> menu(input ? input->createStandardContextMenu() : new QMenu);
    if (menu->parent() != nullptr) {
        menu->setParent(nullptr, menu->windowFlags());
    }
    if (input) {
        menu->addSeparator();
    }
    enum class MenuAction { None, Reset, Remove };
    MenuAction chosen = MenuAction::None;
    if (reset_value && field_path) {
        auto* reset = menu->addAction(tx(Text::PropsResetToDefault));
        connect(reset, &QAction::triggered, menu.get(), [&chosen] { chosen = MenuAction::Reset; });
    }
    auto* remove = menu->addAction(tx(Text::PropsRemoveFromBundle));
    connect(remove, &QAction::triggered, menu.get(), [&chosen] { chosen = MenuAction::Remove; });

    // Capture the choice before exec() returns, then re-resolve live pointers:
    // a queued PropertyLineEdit edit can reparse the bank during exec().
    const QPointer<PropertyEditor> self(this);
    menu->exec(source.mapToGlobal(at));
    menu.reset();
    if (!self || chosen == MenuAction::None) {
        return;
    }
    const auto& banks = session_.workspace().banks();
    if (*bank_index >= banks.size() || !banks[*bank_index].root || banks[*bank_index].root->filename() != bank_file) {
        return;
    }
    const wwiser::Root& live_bank = *banks[*bank_index].root;
    const wwiser::Object* live_object = wq::hirc_object(live_bank, *object_id);
    if (!live_object) {
        return;
    }
    const auto report = [this](const std::optional<QString>& error) {
        if (error) {
            QMessageBox::warning(this, tx(Text::PropsColumnParameter), *error);
        }
    };
    if (chosen == MenuAction::Reset) {
        if (const auto live_field = wq::field_at(live_bank, *field_path)) {
            report(session_.set_field(live_field, *reset_value));
        }
    } else if (chosen == MenuAction::Remove) {
        report(session_.remove_property(*live_object, prop_name));
    }
}

QWidget* PropertyEditor::params_page(const wwiser::Object& object) {
    auto* table = new ValueTable(session_,
                                 {tx(Text::PropsColumnParameter), tx(Text::PropsColumnValue),
                                  tx(Text::PropsColumnRandomFrom), tx(Text::PropsColumnRandomTo)},
                                 QStringLiteral("params-table"), this);
    QTreeWidgetItem* group = nullptr;
    std::optional<wq::ParamGroup> current;
    std::unordered_map<const QTreeWidgetItem*, wq::ObjectParam> stored_properties;
    for (const auto& param : wq::object_params(object)) {
        if (param.group != current) {
            group = table->add_group(group_title(param.group));
            current = param.group;
        }
        auto* row = add_table_param(*table, group, session_, object, param);
        if (can_remove_property(object, param)) {
            stored_properties.emplace(row, param);
        }
    }
    table->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table, &QWidget::customContextMenuRequested, this,
            [this, table, &object, stored_properties = std::move(stored_properties)](const QPoint& at) {
                if (const auto param = stored_properties.find(table->itemAt(at)); param != stored_properties.end()) {
                    show_property_menu(*table->viewport(), at, object, param->second);
                }
            });
    table->finish();
    return list_block(table, this);
}

void PropertyEditor::add_param_pages(const wwiser::Object& object) {
    pages_->add(tx(Text::PropsGeneral), [this, &object] { return compact_params_page(object); });
    pages_->add(tx(Text::PropsTabTable), [this, &object] { return params_page(object); });

    const auto rtpcs = wq::read_rtpcs(wq::NodeView(wwiser::find_object(object, "InitialRTPC")));
    const auto states = wq::read_state_chunk(wq::NodeView(wwiser::find_object(object, "StateChunk")));
    const auto rtpc_title = tx(Text::PropsTabRtpc);
    const auto states_title = tx(Text::PropsTabStates);
    pages_->add(
        QStringLiteral("%1 (%2)").arg(rtpc_title).arg(rtpcs.size()),
        [this, &object] { return game_sync_page(object, SyncPage::Rtpc); }, rtpc_title);
    pages_->add(
        QStringLiteral("%1 (%2)").arg(states_title).arg(states.groups.size()),
        [this, &object] { return game_sync_page(object, SyncPage::States); }, states_title);
}

namespace {

struct BusRoute {
    std::int64_t id;
    const wwiser::Object* bus;
    const wwiser::Object* inherited_from;
};

BusRoute bus_route(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object, const wq::ObjectParam& param) {
    auto id = param.value.int_value();
    const wwiser::Object* source = nullptr;
    if (id == 0 && param.name == "OverrideBusId" && !wwiser::Hierarchy::is_bus(object)) {
        std::unordered_set<const wwiser::Object*> visited{&object};
        for (auto* parent = hierarchy.parent(object); parent && visited.insert(parent).second;
             parent = hierarchy.parent(*parent)) {
            id = wq::node_base(*parent).integer_or("OverrideBusId", 0);
            if (id != 0) {
                source = parent;
                break;
            }
        }
    }
    const auto* bus = id ? hierarchy.object(id, source ? *source : object) : nullptr;
    return {id, bus && wwiser::Hierarchy::is_bus(*bus) ? bus : nullptr, source};
}

void add_range_editors(QVBoxLayout& layout, QHBoxLayout& line, Session& session, const wwiser::Object& object,
                       const wq::ObjectParam& param) {
    const bool can_add_range = param.property && param.info && param.info->ranged;
    if (!(param.min && param.max) && !can_add_range) {
        return;
    }
    auto* row = layout.parentWidget();
    auto* toggle = new QToolButton(row);
    toggle->setObjectName(QStringLiteral("rangeToggle"));
    toggle->setIcon(icons::get(QStringLiteral("chevron-down")));
    toggle->setFixedSize(20, 20);
    const auto hint = tx(Text::PropsColumnRandomFrom) + QStringLiteral(" / ") + tx(Text::PropsColumnRandomTo);
    toggle->setToolTip(hint);
    toggle->setAccessibleName(hint);
    toggle->setCheckable(true);
    toggle->setAutoRaise(true);
    line.addWidget(toggle);

    auto* bounds = new QWidget(row);
    auto* range = new QHBoxLayout(bounds);
    range->setContentsMargins(0, 0, 0, 0);
    const auto add_bound = [&](const wwiser::Field* bound, MissingPart part, Text name) {
        const auto missing =
            can_add_range ? std::optional(MissingProperty{&object, param.info, 0, part}) : std::nullopt;
        auto* editor = compact_value_editor(session, bound ? wwiser::FieldRef(*bound) : wwiser::FieldRef{}, nullptr,
                                            missing, bounds);
        const auto& workspace = session.workspace();
        if ((bound && workspace.field_change(wwiser::FieldRef(*bound))) ||
            property_changed(workspace, object, param, wq::StructureEdit::RangeAdded)) {
            mark_modified(*editor);
        }
        editor->setAccessibleName(tx(name));
        editor->setToolTip(tx(name));
        range->addWidget(editor);
    };
    add_bound(param.min, MissingPart::RangeMin, Text::PropsColumnRandomFrom);
    add_bound(param.max, MissingPart::RangeMax, Text::PropsColumnRandomTo);
    layout.addWidget(bounds);
    bounds->hide();
    QObject::connect(toggle, &QToolButton::toggled, bounds, [bounds, toggle](bool open) {
        toggle->setIcon(icons::get(open ? QStringLiteral("chevron-up") : QStringLiteral("chevron-down")));
        bounds->setVisible(open);
    });
}

}  // namespace

void PropertyEditor::add_compact_param(Inspector& page, const wwiser::Object& object, const wq::ObjectParam& param) {
    const auto label = parameter_label(param);
    auto* row = new QWidget(&page);
    auto* layout = new QVBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    auto* line = new QHBoxLayout;
    layout->addLayout(line);

    const auto* spec = param.info ? &param.info->edit : nullptr;
    std::optional<MissingProperty> missing;
    if (!param.value && param.fallback && param.info) {
        missing = MissingProperty{&object, param.info, *param.fallback};
    }
    auto* editor = compact_value_editor(session_, param.value, spec, missing, row);
    editor->setAccessibleName(label);
    line->addWidget(editor, 1);
    if (missing) {
        localized(editor, Text::PropsDefault, &QWidget::setToolTip);
        editor->setProperty("defaultValue", true);
    }
    const auto& workspace = session_.workspace();
    const auto value_edit = param.value ? wq::StructureEdit::PropAdded : wq::StructureEdit::PropRemoved;
    if (auto* picker = qobject_cast<BusPicker*>(editor)) {
        picker->setObjectName(QStringLiteral("propertyBus"));
        const auto route = bus_route(workspace.hierarchy(), object, param);
        if (route.bus) {
            picker->setItemText(0, object_title(*route.bus));
            picker->setItemIcon(0, object_icon(*route.bus));
        } else {
            const auto icon = spec->editor == wq::Editor::AuxBus ? QStringLiteral("aux-bus") : QStringLiteral("bus");
            picker->setItemIcon(0, icons::get(icon, route.id ? colors::action() : colors::muted()));
            if (route.id) {
                picker->setItemText(0, named_id(workspace.names(), route.id));
            }
        }
        picker->setProperty("defaultValue", route.inherited_from || !route.id);
        if (route.inherited_from) {
            picker->setToolTip(QStringLiteral("%1 ? %2 ? #%3")
                                   .arg(tx(Text::PropsInheritedValue), object_title(*route.inherited_from))
                                   .arg(route.id));
        } else {
            picker->setToolTip(picker->currentText());
        }
        if (route.bus) {
            auto* jump = new QToolButton(row);
            jump->setText(QStringLiteral("↗"));
            jump->setAutoRaise(true);
            jump->setObjectName(QStringLiteral("propertyIcon"));
            jump->setFixedSize(20, 20);
            const auto open = tx(Text::CommonOpenNamed).arg(object_kind_text(*route.bus));
            jump->setToolTip(open);
            jump->setAccessibleName(open);
            connect(jump, &QToolButton::clicked, this,
                    [this, bus = route.bus] { emit navigate(Target::of_object(*bus)); });
            line->addWidget(jump);
        }
    }

    add_range_editors(*layout, *line, session_, object, param);
    QWidget* caption = page.add_row(label, row);
    if ((param.value && workspace.field_change(param.value)) ||
        property_changed(workspace, object, param, value_edit)) {
        mark_modified(qobject_cast<QCheckBox*>(editor) ? *caption : *editor);
    }
    if (can_remove_property(object, param)) {
        for (auto* source : {caption, row, editor}) {
            source->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(
                source, &QWidget::customContextMenuRequested, this,
                [this, source, &object, param](const QPoint& at) { show_property_menu(*source, at, object, param); });
        }
    }
}

QWidget* PropertyEditor::compact_params_page(const wwiser::Object& object) {
    auto* page = new Inspector(this);
    page->setMinimumWidth(0);
    const auto params = wq::object_params(object);
    std::array<std::vector<const wq::ObjectParam*>, static_cast<std::size_t>(ParamCategory::Count)> categories;
    for (const auto& param : params) {
        categories[static_cast<std::size_t>(category_of(param))].push_back(&param);
    }
    const auto add_cards = [&](ParamCategory category) {
        std::optional<wq::ParamGroup> group;
        for (const auto* param : categories[static_cast<std::size_t>(category)]) {
            if (param->group != group) {
                page->add_section(group_title(param->group));
                group = param->group;
            }
            add_compact_param(*page, object, *param);
        }
    };

    page->add_band(tx(Text::PropsBandAudio), QStringLiteral("audio"));
    add_cards(ParamCategory::General);
    add_cards(ParamCategory::Positioning);

    page->add_band(tx(Text::PropsBandMedia), QStringLiteral("media"));
    const auto& hierarchy = session_.workspace().hierarchy();
    const auto media = media_ids(hierarchy, object);
    if (!media.empty()) {
        add_media_rows(*page, media, object);
    }
    add_cards(ParamCategory::Conversion);

    page->add_band(tx(Text::PropsBandPlayback), QStringLiteral("playback"));
    if (object.name() != "CAkSound") {
        add_kind_rows(*page, object);
    }
    add_music_rows(*page, object);
    const auto fx = wwiser::Hierarchy::is_bus(object) ? wq::initial_values(object).object("BusInitialFxParams")
                                                     : wq::node_base(object).object("NodeInitialFxParams");
    const auto chain = wq::read_effect_chain(fx);
    const auto& effect_params = categories[static_cast<std::size_t>(ParamCategory::Effects)];
    if (!chain.effects.empty() || !effect_params.empty()) {
        page->add_section(tx(Text::PropsTabEffects));
        for (const auto* param : effect_params) {
            add_compact_param(*page, object, *param);
        }
        for (const auto& effect : chain.effects) {
            const auto* target = hierarchy.object(effect.fx_id, object);
            const auto label = QString::number(effect.index + 1);
            if (target) {
                page->add_row(label, effect_link(*target));
            } else {
                page->add_row(label, named_id(session_.workspace().names(), effect.fx_id), true);
            }
        }
    }

    page->add_band(tx(Text::ParamsGroupOptimization), QStringLiteral("optimization"));
    add_cards(ParamCategory::Optimization);
    add_object_rows(*page, object);
    page->finish();
    return page;
}

// The parameters of the plugin of an effect object, under the groups of the
// authoring tool, each edited as its table says.
QWidget* PropertyEditor::plugin_page(const wwiser::Object& fx) {
    const wq::PluginFields plugin = wq::plugin_fields(fx);
    std::optional<std::vector<wq::ReflectCurve>> reflect;
    if (plugin.plugin && plugin.plugin->id.number == wq::PluginId::from(wq::kReflect).number &&
        fx.root().version() == 135 && !fx.root().big_endian()) {
        const auto effect = wq::read_effect(fx);
        if (effect.fx_id == wq::kReflect) {
            reflect = wq::reflect_curves(effect.params);
        }
    }
    QStringList columns{tx(Text::PropsColumnParameter), tx(Text::PropsColumnValue)};
    if (reflect) {
        columns.insert(1, tx(Text::PropsCurveShape));
    }
    auto* table = new ValueTable(
        session_, columns, reflect ? QStringLiteral("reflect-plugin-table") : QStringLiteral("plugin-table"), this);
    const int value_column = reflect ? 2 : 1;
    if (plugin.fields.empty()) {
        auto* row = table->add_row(nullptr, tx(Text::PropsPluginBlockUnknown));
        row->setFirstColumnSpanned(true);
    }
    std::vector<std::pair<std::string_view, QTreeWidgetItem*>> groups;  // in the order they come
    const auto add_param = [&](const wq::PluginParam& param, std::string_view fallback_name) {
        QTreeWidgetItem* group = nullptr;
        if (!param.group.empty()) {
            const auto found = std::ranges::find(groups, param.group, &decltype(groups)::value_type::first);
            group = found != groups.end() ? found->second
                                          : groups.emplace_back(param.group, table->add_group(qs(param.group))).second;
        }
        const std::string_view name = param.name.empty() ? fallback_name : param.name;
        return table->add_row(group, qs(param.label.empty() ? name : param.label), qs(name));
    };
    for (const wq::PluginField& value : plugin.fields) {
        const auto name = value.param->name;
        if (plugin.plugin->source == wq::LayoutSource::MatrixReverb && !fx.root().big_endian() &&
            (name == "NumberOfDelays" || name == "DelayLengthsMode")) {
            const bool mode = name == "DelayLengthsMode";
            auto* row = table->add_row(
                nullptr, tx(mode ? Text::PropsMatrixReverbDelayMode : Text::PropsMatrixReverbDelayCount), qs(name));
            auto* choice = new QComboBox(table);
            choice->setObjectName(qs(name));
            for (const auto& option : value.param->edit.choices) {
                const auto label = mode ? tx(option.value == 0 ? Text::PropsMatrixReverbDefaultDelays
                                                               : Text::PropsMatrixReverbCustomDelays)
                                        : QString::number(option.value);
                choice->addItem(label, qlonglong{option.value});
            }
            const auto current = std::get<std::int64_t>(value.value());
            const int current_index = choice->findData(qlonglong{current});
            choice->setCurrentIndex(current_index);
            if (session_.workspace().has_property_edit(fx, name, wq::StructureEdit::MatrixReverb)) {
                mark_modified(*choice);
            }
            table->setItemWidget(row, value_column, choice);
            const auto id = wwiser::Hierarchy::id(fx).value_or(0);
            connect(choice, &QComboBox::activated, table,
                    [this, choice, bank = &fx.root(), id, name, current_index](int i) {
                        if (i == current_index) {
                            return;
                        }
                        const auto selected = choice->itemData(i).toLongLong();
                        // A structure edit replaces the table, so finish the combo box signal first.
                        QTimer::singleShot(0, choice, [this, choice, bank, id, name, current_index, selected] {
                            const auto& files = session_.workspace().banks();
                            const auto file = std::ranges::find_if(
                                files, [bank](const auto& item) { return item.root.get() == bank; });
                            if (file != files.end()) {
                                if (const auto* effect = wwiser::find_hirc_object(*file->root, id)) {
                                    if (session_.set_matrix_reverb(*effect, name, selected)) {
                                        choice->setCurrentIndex(current_index);
                                    }
                                }
                            }
                        });
                    });
            continue;
        }
        QTreeWidgetItem* row = add_param(*value.param, value.field->name());
        if (value.block) {
            table->set_block_value(row, value_column, *value.field, *value.block, &value.param->edit);
        } else {
            table->set_field(row, value_column, *value.field, &value.param->edit);
        }
    }
    if (reflect) {
        auto curves = add_reflect_rows(*table, fx, std::move(*reflect));
        table->finish();
        return curves_block(session_, table, std::move(curves), reflect_choice_, object_id(fx).value_or(0), this);
    }
    table->finish();
    return list_block(table, this);
}

std::vector<CurveEntry> PropertyEditor::add_reflect_rows(ValueTable& table, const wwiser::Object& fx,
                                                         std::vector<wq::ReflectCurve> curves) {
    static constexpr wq::ValueSpec positive{
        wq::Editor::Number, wq::ValueRange{std::numeric_limits<float>::min(), std::numeric_limits<float>::max()}};
    std::ranges::sort(curves, {}, [](const auto& curve) { return curve.spec->name_index; });
    const auto id = object_id(fx).value_or(0);
    auto* group = table.add_group(tx(Text::PropsReflectCurves));
    std::vector<CurveEntry> entries;
    for (auto& curve : curves) {
        const auto name = tx(curve.spec->label);
        const auto x_name = tx(curve.spec->name_index < 3 ? Text::PropsReflectDiffraction : Text::PropsReflectDistance);
        const auto authored = curve.authored();
        const auto* spec = authored.scaling == wq::CurveScaling::Log ? &positive : nullptr;
        const auto y_name = authored.scaling == wq::CurveScaling::Log  ? tx(Text::PropsReflectFrequency)
                            : authored.scaling == wq::CurveScaling::DB ? tx(Text::PropsReflectDecibels)
                                                                       : tx(Text::PropsReflectSpread);
        auto* row = table.add_row(group, name);
        const int index = static_cast<int>(entries.size());
        mark_curve_row(row, index);
        add_curve_points(table, row, authored, index, spec);
        GraphCurve::Edit edit = [this, bank = &fx.root(), id, source = std::move(curve), authored](
                                    std::size_t at, std::size_t count, std::optional<wq::CurvePoint> point) {
            const auto& files = session_.workspace().banks();
            const auto file = std::ranges::find_if(files, [bank](const auto& item) { return item.root.get() == bank; });
            const auto* effect = file == files.end() ? nullptr : wwiser::find_hirc_object(*file->root, id);
            if (!effect) {
                return false;
            }
            auto points = source.points;
            if ((!point || count != 0) ? (at >= points.size() || at >= authored.points.size()) : (at > points.size())) {
                return false;
            }
            const auto position = points.begin() + static_cast<std::ptrdiff_t>(at);
            if (!point) {
                points.erase(position);
            } else {
                const auto y = count && point->y == authored.points[at].y
                                   ? std::optional<double>{points[at].stored_y}
                                   : wq::curve_stored(point->y, authored.scaling);
                if (!y) {
                    session_.log(wwiser::LogLevel::Warning,
                                 tx(Text::FieldEditDoesntFitType)
                                     .arg(QStringLiteral("Y"), QString::number(point->y), QStringLiteral("f32")));
                    return false;
                }
                const wq::ReflectPoint stored{static_cast<float>(point->x), static_cast<float>(*y),
                                              static_cast<std::uint32_t>(point->shape)};
                if (count) {
                    *position = stored;
                } else {
                    points.insert(position, stored);
                }
            }
            if (const auto error = session_.set_reflect_curve(*effect, source.id, points)) {
                session_.log(wwiser::LogLevel::Warning, *error);
                return false;
            }
            return true;
        };
        entries.push_back({{name, authored, spec, std::move(edit)}, index, x_name, y_name});
    }
    return entries;
}

QWidget* PropertyEditor::game_sync_page(const wwiser::Object& object, SyncPage page) {
    auto* table = new ValueTable(
        session_, {tx(Text::PropsColumnName), tx(Text::PropsProperty), tx(Text::PropsColumnValue)},
        page == SyncPage::States ? QStringLiteral("states-table") : QStringLiteral("game-sync-table"), this);
    std::vector<CurveEntry> curves;
    if (page == SyncPage::States) {
        add_state_rows(*table, object);
    } else {
        curves = add_rtpc_rows(*table, object);
    }
    if (table->topLevelItemCount() == 0) {
        auto* row = table->add_row(nullptr, tx(page == SyncPage::States ? Text::PropsNoStates : Text::PropsNoRtpc));
        row->setFirstColumnSpanned(true);
    }
    table->finish();
    if (curves.empty()) {
        return list_block(table, this);
    }
    return curves_block(session_, table, std::move(curves), rtpc_choice_, object_id(object).value_or(0), this);
}

// Per state group: the properties its states change, on music when the
// change applies (StateSyncType), then each state with its values (up to
// v145 they are in a CAkState, since v146 in the object).
void PropertyEditor::add_state_rows(ValueTable& table, const wwiser::Object& object) {
    const auto* chunk = wwiser::find_object(object, "StateChunk");
    const auto states = chunk ? wq::read_state_chunk(wq::NodeView(chunk)) : wq::StateChunk{};
    if (states.groups.empty()) {
        return;
    }
    const auto& workspace = session_.workspace();
    const wq::PluginLayout* plugin = wq::effect_layout(object);
    const auto sync_label = [plugin](std::string_view param, std::int64_t param_id) {
        if (plugin) {
            if (const auto* found = wq::param_by_rtpc_id(*plugin, param_id)) {
                return qs(found->label.empty() ? found->name : found->label);
            }
            return QString::number(param_id);
        }
        return param_label(param);
    };
    QStringList changed;
    for (const auto& property : states.properties) {
        changed << sync_label(property.param, property.param_id);
    }
    // Music says when a state change applies: at once or at a sync point.
    const bool music = object.name().starts_with("CAkMusic");
    auto* title = table.add_group(tx(Text::PropsStatesTitle));
    for (const auto& group : states.groups) {
        auto* group_row = table.add_row(title, named_id(workspace.names(), group.group_id));
        group_row->setExpanded(true);
        table.set_text(group_row, 1, changed.join(QStringLiteral(", ")), true);
        if (music && group.sync_field) {
            auto* row = table.add_row(group_row, QString());
            table.set_text(row, 1, tx(Text::PropsStateSync));
            table.set_field(row, 2, *group.sync_field, &wq::state_sync_spec());
            row->setToolTip(1, tx(Text::PropsStateSyncTip));
            row->setToolTip(2, tx(Text::PropsStateSyncTip));
        }
        for (const auto& state : group.states) {
            const QString name = named_id(workspace.names(), state.state_id);
            const auto values = wq::state_values(state, workspace.hierarchy());
            if (!values || values->empty()) {
                auto* row = table.add_row(group_row, name);
                table.set_text(row, 1,
                               values ? QStringLiteral("—") : tx(Text::PropsStateValuesNotLoaded).arg(state.values_id),
                               true);
                continue;
            }
            for (std::size_t i = 0; i < values->size(); ++i) {
                const auto& value = (*values)[i];
                auto* row = table.add_row(group_row, i == 0 ? name : QString());
                table.set_text(row, 1, sync_label(value.param, value.param_id));
                const wq::ValueSpec* spec = wq::sync_value_spec(value.param, value.param_id, plugin);
                if (value.field) {
                    table.set_field(row, 2, *value.field, spec);
                } else {
                    table.set_text(row, 2, number_text(value.value, spec));
                }
            }
        }
    }
}

// Each RTPC: what drives it and the property, then the points of its curve
// (x of the game parameter, the shape from it, y in property units), each
// edited in place. Each curve is a group of its own: the parameters and
// properties differ.
std::vector<CurveEntry> PropertyEditor::add_rtpc_rows(ValueTable& table, const wwiser::Object& object) {
    const auto* initial = wwiser::find_object(object, "InitialRTPC");
    const auto rtpcs = initial ? wq::read_rtpcs(wq::NodeView(initial)) : std::vector<wq::Rtpc>{};
    std::vector<CurveEntry> curves;
    if (rtpcs.empty()) {
        return curves;
    }
    const auto& workspace = session_.workspace();
    const wq::PluginLayout* plugin = wq::effect_layout(object);
    auto* title = table.add_group(tx(Text::PropsGameParametersRtpc));
    for (const auto& rtpc : rtpcs) {
        QString control = named_id(workspace.names(), rtpc.control_id);
        if (rtpc.source == wq::RtpcSource::Modulator) {
            if (const auto* modulator = workspace.hierarchy().object(rtpc.control_id)) {
                control = object_title(*modulator);
            }
            control = tx(Text::PropsModulator).arg(control);
        }
        auto* row = table.add_row(title, control);
        const QString property = plugin ? [&] {
            if (const auto* found = wq::param_by_rtpc_id(*plugin, rtpc.param_id)) {
                return qs(found->label.empty() ? found->name : found->label);
            }
            return QString::number(rtpc.param_id);
        }()
                                        : param_label(rtpc.param);
        table.set_text(row, 1, property);
        const wq::ValueSpec* spec = wq::sync_value_spec(rtpc.param, rtpc.param_id, plugin);
        const int index = static_cast<int>(curves.size());
        mark_curve_row(row, index);
        add_curve_points(table, row, rtpc.curve, index, spec);
        const auto parameter = rtpc.source == wq::RtpcSource::GameParameter ? rtpc.control_id : 0;
        curves.push_back({{property, rtpc.curve, spec}, index, control, property, parameter});
    }
    return curves;
}

}  // namespace wq::gui
