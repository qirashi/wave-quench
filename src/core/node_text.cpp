#include "core/node_text.h"

#include "core/media_names.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/names.h>
#include <wwiser/value.h>

#include <array>
#include <format>

namespace wq {
namespace {

std::string_view attribute(const wwiser::Attributes& attributes, std::string_view key) {
    for (const auto& item : attributes) {
        if (item.key == key) {
            return item.value;
        }
    }
    return {};
}

// "0x0403 [Play]" -> "Play".
std::string bracket_text(std::string_view text) {
    const auto open = text.find('[');
    const auto close = text.rfind(']');
    if (open == std::string_view::npos || close == std::string_view::npos || close <= open) {
        return std::string(text);
    }
    return std::string(text.substr(open + 1, close - open - 1));
}

}  // namespace

std::string id_name(const wwiser::FieldRef& field) {
    if (field.type() != wwiser::FieldType::Sid && field.type() != wwiser::FieldType::Tid) {
        return {};
    }
    const auto attributes = field.attributes();
    for (const std::string_view key : {"hashname", "guidname", "objpath", "path"}) {
        if (const auto value = attribute(attributes, key); !value.empty()) {
            return std::string(value);
        }
    }
    return {};
}

std::string object_name(const wwiser::Object& object) {
    const auto* field = wwiser::Hierarchy::id_field(object);
    if (!field) {
        return {};
    }
    const auto attributes = field->attributes();
    for (const std::string_view key : {"hashname", "guidname", "objpath", "path"}) {
        if (const auto value = attribute(attributes, key); !value.empty()) {
            std::string name(value);
            return key == "objpath" ? last_part(std::move(name)) : name;
        }
    }
    return {};
}

std::string sound_source_name(const wwiser::Object& object) {
    if (object.name() != "CAkSound") {
        return {};
    }
    const auto sources = wwiser::Hierarchy::sources(object);
    if (sources.size() != 1) {
        return {};
    }
    return source_file_name(object.root().names(), sources.front().source_id);
}

std::string_view object_kind(const wwiser::Object& object) {
    std::string_view name = object.name();
    if (name.starts_with("CAk")) {
        name.remove_prefix(3);
    }
    return name;
}

std::string field_text(const wwiser::FieldRef& field) {
    if (const auto* formatter = field.formatter()) {
        return formatter->format(field.type(), field.value());
    }
    return wwiser::python_str(field.value());
}

const wwiser::Object* field_owner(const wwiser::Node& node) {
    for (const wwiser::Node* up = node.parent(); up; up = up->parent()) {
        const auto* parent = up->parent();
        if (up->kind() == wwiser::NodeKind::Object &&
            (!parent || parent->kind() == wwiser::NodeKind::Root || parent->name() == "listLoadedItem")) {
            return static_cast<const wwiser::Object*>(up);
        }
    }
    return nullptr;
}

std::string owner_text(const wwiser::Object& object) {
    const auto* id = wwiser::Hierarchy::id_field(object);
    return id ? std::format("{} {}", object_kind(object), wwiser::python_str(id->value())) : std::string(object.name());
}

std::string action_type(const wwiser::Object& action) {
    const auto* field = wwiser::direct_field(action, "ulActionType");
    return field ? bracket_text(field_text(*field)) : std::string{};
}

std::string reported_plugin_label(const wwiser::Names* names, std::int64_t id) {
    const auto* plugin = names ? names->plugin(static_cast<std::uint32_t>(id)) : nullptr;
    if (!plugin) {
        return {};
    }
    if (plugin->name.empty() || plugin->dll.empty() || plugin->name == plugin->dll) {
        return plugin->name.empty() ? plugin->dll : plugin->name;
    }
    return std::format("{} ({})", plugin->name, plugin->dll);
}

std::string effect_plugin(const wwiser::Object& effect) {
    for (const auto& child : effect.children()) {
        if (child->kind() == wwiser::NodeKind::Object && child->name() == "FxBaseInitialValues") {
            const auto* field = wwiser::direct_field(*child, "fxID");
            if (!field) {
                return {};
            }
            if (const auto id = wwiser::as_int(field->value())) {
                if (auto label = reported_plugin_label(effect.root().names(), *id); !label.empty()) {
                    return label;
                }
            }
            return bracket_text(field_text(*field));
        }
    }
    return {};
}

std::string_view storage_name(wwiser::MediaStorage storage) {
    switch (storage) {
        case wwiser::MediaStorage::Bank: return "bank";
        case wwiser::MediaStorage::Prefetch: return "prefetch";
        case wwiser::MediaStorage::Streamed: return "streamed";
    }
    return {};
}

std::string size_text(std::uint64_t bytes) {
    constexpr std::array units{"B", "KB", "MB", "GB"};
    double value = static_cast<double>(bytes);
    std::size_t unit = 0;
    while (value >= 1024.0 && unit + 1 < units.size()) {
        value /= 1024.0;
        ++unit;
    }
    return unit == 0 ? std::format("{} B", bytes) : std::format("{:.1f} {}", value, units[unit]);
}

}  // namespace wq
