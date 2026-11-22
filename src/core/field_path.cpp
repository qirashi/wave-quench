#include "core/field_path.h"

#include "core/node_text.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <charconv>
#include <format>
#include <string_view>

namespace wq {
namespace {

// "name" for the first node of that name among its siblings, else "name#n".
std::string step_of(const wwiser::Node& node) {
    std::size_t index = 0;
    if (const wwiser::Node* parent = node.parent()) {
        for (const wwiser::Node* sibling : parent->children()) {
            if (sibling == &node) {
                break;
            }
            index += sibling->name() == node.name() ? 1 : 0;
        }
    }
    return index == 0 ? std::string(node.name()) : std::format("{}#{}", node.name(), index);
}

const wwiser::Node* child_at(const wwiser::Node& node, std::string_view step) {
    std::string_view name = step;
    std::size_t index = 0;
    if (const auto hash = step.rfind('#'); hash != std::string_view::npos) {
        const std::string_view number = step.substr(hash + 1);
        if (std::from_chars(number.data(), number.data() + number.size(), index).ec == std::errc{}) {
            name = step.substr(0, hash);
        }
    }
    for (const wwiser::Node* child : node.children()) {
        if (child->name() == name && index-- == 0) {
            return child;
        }
    }
    return nullptr;
}

}  // namespace

FieldPath field_path_of(const wwiser::FieldRef& value) {
    const wwiser::Field& field = value.field();
    FieldPath path;
    path.part = value.part_index();
    const wwiser::Node* start = nullptr;
    if (const auto* owner = field_owner(field)) {
        if (const auto id = wwiser::Hierarchy::id(*owner)) {
            path.object = id;
            start = owner;
        }
    }
    for (const wwiser::Node* node = &field; node && node != start && node->parent(); node = node->parent()) {
        path.steps.push_back(step_of(*node));
    }
    std::ranges::reverse(path.steps);
    return path;
}

const wwiser::Object* hirc_object(const wwiser::Root& bank, std::int64_t id) {
    const auto items = wwiser::hirc_items(bank);
    const auto found =
        std::ranges::find_if(items, [id](const wwiser::Object* item) { return wwiser::Hierarchy::id(*item) == id; });
    return found == items.end() ? nullptr : *found;
}

wwiser::FieldRef field_at(const wwiser::Root& bank, const FieldPath& path) {
    const wwiser::Node* node = &bank;
    if (path.object) {
        node = hirc_object(bank, *path.object);
    }
    for (const auto& step : path.steps) {
        if (!node) {
            return {};
        }
        node = child_at(*node, step);
    }
    if (!node || node->kind() != wwiser::NodeKind::Field) {
        return {};
    }
    const auto& field = static_cast<const wwiser::Field&>(*node);
    if (!path.part) {
        return field;
    }
    return *path.part < field.parts().size() ? wwiser::FieldRef(field, *path.part) : wwiser::FieldRef{};
}

}  // namespace wq
