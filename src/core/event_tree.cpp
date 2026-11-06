#include "core/event_tree.hpp"

namespace wwtools {
namespace {

bool is_event(const wwiser::Object& object) {
    return object.name() == "CAkEvent" || object.name() == "CAkDialogueEvent";
}

bool is_action(const wwiser::Object& object) {
    return object.name().starts_with("CAkAction");
}

}  // namespace

std::vector<EventNode> event_children(const wwiser::Hierarchy& hierarchy, const EventNode& node) {
    std::vector<EventNode> children;
    if (node.media || !node.object) {
        return children;
    }
    const auto& object = *node.object;
    if (object.name() == "CAkEvent") {
        for (const auto* action : hierarchy.actions(object)) {
            children.push_back({action, std::nullopt});
        }
        return children;
    }
    if (is_action(object)) {
        if (const auto* target = hierarchy.target(object)) {
            children.push_back({target, std::nullopt});
        }
        return children;
    }
    // dialogue events list the audio nodes of their decision tree
    for (const auto* child : hierarchy.children(object)) {
        if (!is_event(*child)) {
            children.push_back({child, std::nullopt});
        }
    }
    for (const auto& source : wwiser::Hierarchy::sources(object)) {
        children.push_back({&object, source});
    }
    return children;
}

}  // namespace wwtools
