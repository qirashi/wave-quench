#include "property_editor.h"

#include "blocks.h"
#include "curve_graph.h"
#include "gui_text.h"
#include "object_kinds.h"
#include "param_names.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "value_table.h"

#include "core/effects.h"
#include "core/object_params.h"
#include "core/rtpc.h"
#include "core/states.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <QStringList>

#include <algorithm>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// The tables of an audio object or a bus: its settings by group (General)
// and what states and game parameters change in it (Game sync).

namespace wq::gui {

QWidget* PropertyEditor::params_page(const wwiser::Object& object) {
    auto* table = new ValueTable(session_,
                                 {tx(Text::PropsColumnParameter), tx(Text::PropsColumnValue),
                                  tx(Text::PropsColumnRandomFrom), tx(Text::PropsColumnRandomTo)},
                                 QStringLiteral("params-table"), this);
    QTreeWidgetItem* group = nullptr;
    std::optional<wq::ParamGroup> current;
    for (const auto& param : wq::object_params(object)) {
        if (param.group != current) {
            group = table->add_group(group_title(param.group));
            current = param.group;
        }
        QString label = param_label(param.name);
        if (param.nth > 0) {
            label = label.contains(QLatin1String("%1")) ? label.arg(param.nth)
                                                        : QStringLiteral("%1 %2").arg(label).arg(param.nth);
        }
        auto* row = table->add_row(group, label, qs(param.name));
        if (param.value) {
            table->set_field(row, 1, param.value, param.info ? &param.info->edit : nullptr);
            if (param.property &&
                session_.workspace().property_added(object, param.info ? param.info->name : param.name)) {
                row->setForeground(1, colors::modified());
            }
        } else if (param.fallback && param.info) {
            table->set_missing_property(row, 1, object, *param.info, *param.fallback);
        }
        if (param.min && param.max) {
            table->set_field(row, 2, *param.min);
            table->set_field(row, 3, *param.max);
            if (session_.workspace().property_added(object, param.info ? param.info->name : param.name,
                                                    wq::StructureEdit::RangeAdded)) {
                row->setForeground(2, colors::modified());
                row->setForeground(3, colors::modified());
            }
        } else if (param.property && param.info && param.info->ranged) {
            table->set_missing_property(row, 2, object, *param.info, 0, MissingPart::RangeMin);
            table->set_missing_property(row, 3, object, *param.info, 0, MissingPart::RangeMax);
        }
    }
    table->finish();
    return list_block(table, this);
}

// The parameters of the plugin of an effect object, under the groups of the
// authoring tool, each edited as its table says.
QWidget* PropertyEditor::plugin_page(const wwiser::Object& fx) {
    auto* table = new ValueTable(session_, {tx(Text::PropsColumnParameter), tx(Text::PropsColumnValue)},
                                 QStringLiteral("plugin-table"), this);
    const wq::PluginFields plugin = wq::plugin_fields(fx);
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
        QTreeWidgetItem* row = add_param(*value.param, value.field->name());
        if (value.block) {
            table->set_block_value(row, 1, *value.field, *value.block, &value.param->edit);
        } else {
            table->set_field(row, 1, *value.field, &value.param->edit);
        }
    }
    table->finish();
    return list_block(table, this);
}

QWidget* PropertyEditor::game_sync_page(const wwiser::Object& object) {
    auto* table =
        new ValueTable(session_, {tx(Text::PropsColumnName), tx(Text::PropsProperty), tx(Text::PropsColumnValue)},
                       QStringLiteral("game-sync-table"), this);
    add_state_rows(*table, object);
    auto curves = add_rtpc_rows(*table, object);
    if (table->topLevelItemCount() == 0) {
        auto* row = table->add_row(nullptr, tx(Text::PropsNoGameSync));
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
    QStringList changed;
    for (const auto& property : states.properties) {
        changed << param_label(property.param);
    }
    const wq::PluginLayout* plugin = wq::effect_layout(object);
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
                table.set_text(row, 1, param_label(value.param));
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
        const QString property = param_label(rtpc.param);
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
