#include "core/states.h"
#include "project/project_builder.h"
#include "project/property_rules.h"

#include <wwiser/hierarchy.h>

#include <format>

// <StateInfo> of audio objects, busses and effects: the properties states may
// change, the state groups and, per state, a CustomState with the values.

namespace wq::project {
namespace {

bool legacy_effect_slot(ProjectVersion version, std::string_view name) {
    return has_modern_schema(version) && name != "BypassEffect" && name.starts_with("BypassEffect");
}

}  // namespace

void ProjectBuilder::apply_states(const NodeView& chunk, ProjectObject& out) {
    apply_states(read_state_chunk(chunk), out, object_parameter);
}

void ProjectBuilder::apply_states(const StateChunk& states, ProjectObject& out, const PropertyResolver& resolve) {
    if (states.groups.empty()) {
        return;
    }
    XmlElement properties("StatePropertyList");
    for (const StateProperty& property : states.properties) {
        if (const std::optional<ParameterProperty> target = resolve(property.param_id, property.param)) {
            properties.add("Property").attr("Name", target->name);
        } else {
            note(Text::ExportStatePropertyNotCarried, property.param);
        }
    }
    XmlElement groups("StateGroupList");
    XmlElement custom("CustomStateList");
    for (const StateGroupUse& group : states.groups) {
        const std::optional<ObjectRef> group_object = group_ref(group.group_id, true);
        if (!group_object) {
            continue;
        }
        XmlElement& group_info = groups.add("StateGroupInfo");
        if (!has_unified_schema(options_.version) && group.sync_type != 0) {
            group_info.attr("MusicSyncType", std::to_string(group.sync_type));
        }
        group_info.add(object_ref(*group_object, "StateGroupRef"));
        if (has_unified_schema(options_.version) && group.sync_type != 0) {
            XmlElement& sync = group_info.add("StateGroupInfo");
            sync.attr("Name", "").attr("ID", Guid::from_key(std::format("state-group-info:{}:{}", out.id().text(),
                                                                        group.group_id))
                                                .text());
            sync.add("PropertyList").add(property_xml({"MusicSyncType", PropType::Int16, group.sync_type}));
        }
        for (const StateAssignment& state : group.states) {
            if (const auto state_object = state_ref(group.group_id, state.state_id)) {
                XmlElement& item = custom.add("CustomState");
                item.add(object_ref(*state_object, "StateRef"));
                const std::string key = std::format("{}:{}:{}", out.id().text(), group.group_id, state.state_id);
                item.add(custom_state(state, key, states.properties, resolve).to_xml());
            }
        }
    }
    if (!properties.has_children() && !groups.has_children()) {
        return;
    }
    XmlElement info("StateInfo");
    // Older banks store state values without a property list. Wwise rejects an empty list.
    if (properties.has_children()) {
        info.add(std::move(properties));
    }
    if (groups.has_children()) {
        info.add(std::move(groups));
    }
    if (custom.has_children()) {
        info.add(std::move(custom));
    }
    out.section("StateInfo") = std::move(info);
    ++report_.state_objects;
}

// <CustomState ShortID=CAkState id> with the values of the state. Since v146
// the values are in the state itself and there's no CAkState id: no ShortID,
// the GUID comes from `key` (object, group, state). A property the state leaves
// out is 0 in the bank; the authoring tool would take the default of the property
// instead (an effect's -12 dB), so it is written as 0.
ProjectObject ProjectBuilder::custom_state(const StateAssignment& state, std::string_view key,
                                         const std::vector<StateProperty>& listed, const PropertyResolver& resolve) {
    const bool own_values = state.values_id == 0;
    ProjectObject out("CustomState", "",
                      Guid::from_key(own_values ? std::format("custom-state:{}", key)
                                                : std::format("custom-state:{}", state.values_id)),
                      own_values ? std::nullopt : std::optional(static_cast<std::uint32_t>(state.values_id)));
    const auto values = state_values(state, workspace_.hierarchy());
    if (!values) {
        note(Text::ExportStateValuesNotFound);
        return out;
    }
    for (const StateValue& value : *values) {
        const std::optional<ParameterProperty> target = resolve(value.param_id, value.param);
        if (!target) {
            note(Text::ExportStateValueNotCarried, value.param);
            continue;
        }
        out.set(target->name, target->type, typed_value(target->type, value.offset()));
    }
    for (const StateProperty& property : listed) {
        const std::optional<ParameterProperty> target = resolve(property.param_id, property.param);
        if (target && !out.has(target->name) && !legacy_effect_slot(options_.version, target->name)) {
            out.set(target->name, target->type, typed_value(target->type, 0));
        }
    }
    return out;
}

}  // namespace wq::project
