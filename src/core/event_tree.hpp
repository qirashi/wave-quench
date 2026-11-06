#pragma once

#include <wwiser/hierarchy.hpp>
#include <wwiser/node.hpp>

#include <optional>
#include <vector>

// The events view: event -> actions -> played object -> children -> .wem.

namespace wwtools {

// An object of the tree, or one of its audio sources.
struct EventNode {
    const wwiser::Object* object = nullptr;
    std::optional<wwiser::MediaRef> media;
};

// Children of a node: an event's actions, an action's target, an object's
// children and then its own sources. Sources have no children.
std::vector<EventNode> event_children(const wwiser::Hierarchy& hierarchy, const EventNode& node);

}  // namespace wwtools
