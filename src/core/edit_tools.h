#pragma once

#include <wwiser/errors.h>
#include <wwiser/node.h>

#include <format>
#include <string_view>
#include <vector>

// Helpers of the structure edits (variants.h, music_edit.h).

namespace wq {

// The first list of that name in the node or deeper, or nullptr.
inline wwiser::List* find_list(wwiser::Node& node, std::string_view name) {
    for (const auto& child : node.children()) {
        if (child->kind() == wwiser::NodeKind::List && child->name() == name) {
            return static_cast<wwiser::List*>(child);
        }
        if (wwiser::List* found = find_list(*child, name)) {
            return found;
        }
    }
    return nullptr;
}

inline const wwiser::List* find_list(const wwiser::Node& node, std::string_view name) {
    for (wwiser::Node* child : node.children()) {
        if (child->kind() == wwiser::NodeKind::List && child->name() == name) {
            return static_cast<const wwiser::List*>(child);
        }
        if (const wwiser::List* found = find_list(*child, name)) {
            return found;
        }
    }
    return nullptr;
}

// The items of a list, to edit.
inline std::vector<wwiser::Object*> list_items(wwiser::List& list) {
    std::vector<wwiser::Object*> items;
    for (const auto& child : list.children()) {
        if (child->kind() == wwiser::NodeKind::Object) {
            items.push_back(static_cast<wwiser::Object*>(child));
        }
    }
    return items;
}

// Throws wwiser::Error if the edited bank parses with more errors or skips.
inline void check_parsed(const wwiser::Root& before, const wwiser::Root& after) {
    if (after.error_count() > before.error_count() || after.skip_count() > before.skip_count()) {
        throw wwiser::Error(std::format("{}: the edited bank doesn't parse cleanly ({} errors, {} skipped)",
                                        before.filename(), after.error_count(), after.skip_count()));
    }
}

}  // namespace wq
