#include "core/states.hpp"
#include "project/project_builder.hpp"
#include "project/property_rules.hpp"

#include <wwiser/hierarchy.hpp>

#include <format>

// <StateInfo> of audio objects, busses and effects: the properties states may
// change, the state groups and, per state, a CustomState with the values.

namespace wwtools::project {

void ProjectBuilder::apply_states(const NodeView& chunk, WwiseObject& out) {
    apply_states(read_state_chunk(chunk), out, object_parameter);
}

void ProjectBuilder::apply_states(const StateChunk& states, WwiseObject& out, const PropertyResolver& resolve) {
    if (states.groups.empty()) {
        return;
    }
    XmlElement info("StateInfo");
    XmlElement& properties = info.add("StatePropertyList");
    for (const StateProperty& property : states.properties) {
        if (const std::optional<ParameterProperty> target = resolve(property.param_id, property.param)) {
            properties.add("Property").attr("Name", target->name);
        } else {
            note(std::format("Свойство {} по состояниям не перенесено (объектов)", property.param));
        }
    }
    XmlElement& groups = info.add("StateGroupList");
    XmlElement custom("CustomStateList");
    for (const StateGroupUse& group : states.groups) {
        const std::optional<ObjectRef> group_object = group_ref(group.group_id, true);
        if (!group_object) {
            continue;
        }
        XmlElement& group_info = groups.add("StateGroupInfo");
        if (group.sync_type != 0) {
            group_info.attr("MusicSyncType", std::to_string(group.sync_type));
        }
        group_info.add(object_ref(*group_object, "StateGroupRef"));
        for (const StateAssignment& state : group.states) {
            if (const auto state_object = state_ref(group.group_id, state.state_id)) {
                XmlElement& item = custom.add("CustomState");
                item.add(object_ref(*state_object, "StateRef"));
                item.add(custom_state(state.values_id, states.properties, resolve).to_xml());
            }
        }
    }
    if (custom.has_children()) {
        info.add(std::move(custom));
    }
    if (properties.has_children() || groups.has_children()) {
        out.section("StateInfo") = std::move(info);
        ++report_.state_objects;
    }
}

// <CustomState ShortID=CAkState id> with the values of the state. A property
// the state leaves out is 0 in the bank; Wwise would take the default of the
// property instead (an effect's -12 dB), so it is written as 0.
WwiseObject ProjectBuilder::custom_state(std::int64_t values_id, const std::vector<StateProperty>& listed,
                                         const PropertyResolver& resolve) {
    WwiseObject out("CustomState", "", Guid::from_key(std::format("custom-state:{}", values_id)),
                    static_cast<std::uint32_t>(values_id));
    const wwiser::Object* state = workspace_.hierarchy().object(values_id);
    if (!state) {
        note("Значения состояний не найдены в банках (состояний)");
        return out;
    }
    for (const StateValue& value : read_state_values(NodeView(state))) {
        const std::optional<ParameterProperty> target = resolve(value.param_id, value.param);
        if (!target) {
            note(std::format("Значение свойства {} по состояниям не перенесено (значений)", value.param));
            continue;
        }
        out.set(target->name, target->type, typed_value(target->type, value.value));
    }
    for (const StateProperty& property : listed) {
        const std::optional<ParameterProperty> target = resolve(property.param_id, property.param);
        if (target && !out.has(target->name)) {
            out.set(target->name, target->type, typed_value(target->type, 0));
        }
    }
    return out;
}

}  // namespace wwtools::project
