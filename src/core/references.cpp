#include "core/references.h"

#include "core/media.h"
#include "core/node_text.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <algorithm>
#include <format>

namespace wwtools {
namespace {

bool is_reference(const wwiser::Field& field, std::int64_t id) {
    const bool id_type = field.type() == wwiser::FieldType::Tid || field.type() == wwiser::FieldType::Sid;
    return id_type && field.physical() && field.int_value() == id;
}

void collect_fields(wwiser::Node& node, std::int64_t id, const wwiser::Field* own,
                    std::vector<wwiser::Field*>& found) {
    for (const auto& child : node.children()) {
        if (child->kind() == wwiser::NodeKind::Field) {
            auto& field = static_cast<wwiser::Field&>(*child);
            if (&field != own && is_reference(field, id)) {
                found.push_back(&field);
            }
        }
        collect_fields(*child, id, own, found);
    }
}

// The HIRC objects of a bank, to edit.
std::vector<wwiser::Object*> hirc_objects(wwiser::Root& bank) {
    std::vector<wwiser::Object*> objects;
    wwiser::Object* chunk = wwiser::find_object(bank, "HircChunk");
    if (!chunk) {
        return objects;
    }
    for (const auto& child : chunk->children()) {
        if (child->kind() != wwiser::NodeKind::List || child->name() != "listLoadedItem") {
            continue;
        }
        for (const auto& item : child->children()) {
            if (item->kind() == wwiser::NodeKind::Object) {
                objects.push_back(static_cast<wwiser::Object*>(item.get()));
            }
        }
    }
    return objects;
}

// The list item a field is in, if its parent is one of that name.
wwiser::Object* item_of(const wwiser::Field& field, std::string_view item) {
    wwiser::Node* parent = field.parent();
    const bool matches = parent && parent->kind() == wwiser::NodeKind::Object && parent->name() == item &&
                         parent->parent() && parent->parent()->kind() == wwiser::NodeKind::List;
    return matches ? static_cast<wwiser::Object*>(parent) : nullptr;
}

bool is_action(const wwiser::Object& object) {
    return object.name().starts_with("CAkAction");
}

// A NodeID of a switch package: the field goes, ulNumItems counts one less.
void remove_switch_node(wwiser::Field& node) {
    wwiser::Node* list = node.parent();
    wwiser::Node* package = list ? list->parent() : nullptr;
    wwiser::Field* count = package ? wwiser::find_field(*package, "ulNumItems") : nullptr;
    if (!count) {
        throw wwiser::Error("NodeID outside of a switch package");
    }
    count->set_value(count->int_value() - 1);
    node.root().remove_node(node);
}

// What the reference becomes; actions on the object are only noted, they go
// after every field is fixed (their fields are among them).
ReferenceFix fix_reference(wwiser::Object& object, wwiser::Field& field, std::int64_t id) {
    const std::string_view name = field.name();
    if (name == "ulChildID") {
        wwiser::remove_child(object, id);
        return ReferenceFix::Child;
    }
    if (name == "NodeID" && field.parent() && field.parent()->name() == "NodeList") {
        remove_switch_node(field);
        return ReferenceFix::SwitchNode;
    }
    struct ItemFix {
        std::string_view field;
        std::string_view item;
        ReferenceFix fix;
    };
    static constexpr ItemFix kItems[] = {
        {"ulPlayID", "AkPlaylistItem", ReferenceFix::PlaylistItem},
        {"ulNodeID", "AkSwitchNodeParams", ReferenceFix::SwitchParams},
        {"ulAssociatedChildID", "CAssociatedChildData", ReferenceFix::LayerChild},
        {"ulActionID", "Action", ReferenceFix::EventAction},
    };
    for (const auto& item_fix : kItems) {
        if (name != item_fix.field) {
            continue;
        }
        if (wwiser::Object* item = item_of(field, item_fix.item)) {
            wwiser::remove_item(*item);
            return item_fix.fix;
        }
    }
    if (name == "idExt" && is_action(object)) {
        return ReferenceFix::Action;
    }
    return ReferenceFix::Kept;
}

}  // namespace

std::vector<Reference> references(std::span<const wwiser::Root* const> banks, std::int64_t id) {
    std::vector<Reference> found;
    for (const auto* bank : banks) {
        for (const auto* object : hirc_items(*bank)) {
            const wwiser::Field* own = id_field(*object);
            for (const auto* node : wwiser::find_all(*object, wwiser::NodeQuery::valued(id))) {
                if (node->kind() != wwiser::NodeKind::Field || node == own) {
                    continue;
                }
                const auto& field = static_cast<const wwiser::Field&>(*node);
                if (field.type() == wwiser::FieldType::Tid || field.type() == wwiser::FieldType::Sid) {
                    found.push_back({object, &field});
                }
            }
        }
    }
    return found;
}

std::vector<DroppedReference> drop_references(wwiser::Root& bank, std::int64_t id, const ObjectFilter& changes) {
    std::vector<DroppedReference> dropped;
    std::vector<std::int64_t> actions;
    for (wwiser::Object* object : hirc_objects(bank)) {
        const auto object_id = wwiser::Hierarchy::id(*object).value_or(0);
        if (changes && !changes(object_id)) {
            continue;
        }
        std::vector<wwiser::Field*> fields;
        collect_fields(*object, id, id_field(*object), fields);
        for (wwiser::Field* field : fields) {
            std::string name(field->name());  // the field may go with the fix
            const auto fix = fix_reference(*object, *field, id);
            if (fix == ReferenceFix::Action) {
                actions.push_back(object_id);
            }
            dropped.push_back({object_id, std::move(name), fix});
        }
    }
    for (const auto action : actions) {
        wwiser::remove_hirc_object(bank, action);
        const auto entries = drop_references(bank, action);
        dropped.insert(dropped.end(), entries.begin(), entries.end());
    }
    return dropped;
}

}  // namespace wwtools
