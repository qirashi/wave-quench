// wave-quench-cli events: the events of the files as a tree of what they play.

#include "commands.h"

#include "core/event_tree.h"
#include "core/node_text.h"

#include <wwiser/hierarchy.h>
#include <wwiser/value.h>

#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <unordered_set>

namespace wq::cli {

namespace {

std::string node_line(const wq::Workspace& workspace, const wq::EventNode& node) {
    if (node.media) {
        const auto locations = workspace.locate_media(node.media->source_id);
        std::string places;
        for (const auto& location : locations) {
            places += (places.empty() ? "" : ", ") + workspace.location_name(location);
        }
        return std::format("{}.wem [{}] {}", node.media->source_id, wq::storage_name(node.media->storage),
                           places.empty() ? "(not loaded)" : places);
    }
    const auto& object = *node.object;
    const auto* id = wwiser::Hierarchy::id_field(object);
    const auto name = wq::object_name(object);
    const auto action = wq::action_type(object);
    return std::format("{}{} {}{}", wq::object_kind(object), action.empty() ? "" : " " + action,
                       id ? wwiser::python_str(id->value()) : "?", name.empty() ? "" : " " + name);
}

void print_tree(const wq::Workspace& workspace, const wq::EventNode& node, int depth,
                std::unordered_set<const wwiser::Object*>& path) {
    std::cout << std::string(static_cast<std::size_t>(depth) * 2, ' ') << node_line(workspace, node) << '\n';
    if (node.media || !path.insert(node.object).second) {
        return;
    }
    for (const auto& child : wq::event_children(workspace.hierarchy(), node)) {
        print_tree(workspace, child, depth + 1, path);
    }
    path.erase(node.object);
}

}  // namespace

int events(const wq::Workspace& workspace) {
    for (const auto* event : workspace.hierarchy().events()) {
        std::unordered_set<const wwiser::Object*> path;
        print_tree(workspace, {event, std::nullopt}, 0, path);
    }
    return 0;
}

}  // namespace wq::cli
