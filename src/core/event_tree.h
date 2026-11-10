#pragma once

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <optional>
#include <vector>

// The events view: event -> actions -> played object -> children -> .wem.

namespace wq {

// CAkEvent or CAkDialogueEvent.
bool is_event(const wwiser::Object& object);
// CAkAction* of any type.
bool is_action(const wwiser::Object& object);

// An object of the tree, or one of its audio sources.
struct EventNode {
    const wwiser::Object* object = nullptr;
    std::optional<wwiser::MediaRef> media;
};

// Children of a node: an event's actions, an action's target, an object's
// children and then its own sources. Sources have no children.
std::vector<EventNode> event_children(const wwiser::Hierarchy& hierarchy, const EventNode& node);

}  // namespace wq
