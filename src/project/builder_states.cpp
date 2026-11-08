#include "core/states.hpp"
#include "project/project_builder.hpp"
#include "project/property_rules.hpp"

#include <wwiser/hierarchy.hpp>

#include <cmath>
#include <format>

// <StateInfo> of audio objects and busses: the properties states may change,
// the state groups and, per state, a CustomState with the values.

namespace wwtools::project {
namespace {

PropValue state_value(const ParameterProperty& property, double value) {
    switch (property.type) {
        case PropType::Bool: return value != 0;
        case PropType::Int16:
        case PropType::Int32: return static_cast<std::int64_t>(std::lround(value));
        case PropType::Real32:
        case PropType::Real64: return value;
    }
    return value;
}

}  // namespace

void ProjectBuilder::apply_states(const NodeView& chunk, WwiseObject& out) {
    const StateChunk states = read_state_chunk(chunk);
    if (states.groups.empty()) {
        return;
    }
    XmlElement info("StateInfo");
    XmlElement& properties = info.add("StatePropertyList");
    for (const StateProperty& property : states.properties) {
        if (const std::optional<ParameterProperty> target = parameter_property(property.param)) {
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
                item.add(custom_state(state.values_id).to_xml());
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

// <CustomState ShortID=CAkState id> with the values of the state.
WwiseObject ProjectBuilder::custom_state(std::int64_t values_id) {
    WwiseObject out("CustomState", "", Guid::from_key(std::format("custom-state:{}", values_id)),
                    static_cast<std::uint32_t>(values_id));
    const wwiser::Object* state = workspace_.hierarchy().object(values_id);
    if (!state) {
        note("Значения состояний не найдены в банках (состояний)");
        return out;
    }
    for (const StateValue& value : read_state_values(NodeView(state))) {
        const std::optional<ParameterProperty> target = parameter_property(value.param);
        if (!target) {
            note(std::format("Значение свойства {} по состояниям не перенесено (значений)", value.param));
            continue;
        }
        out.set(target->name, target->type, state_value(*target, value.value));
    }
    return out;
}

}  // namespace wwtools::project
