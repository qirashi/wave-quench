#include "core/workspace.h"

#include "core/media_checks.h"
#include "core/node_text.h"

#include <algorithm>
#include <format>
#include <iterator>
#include <map>
#include <set>
#include <tuple>

namespace wq {
namespace {

bool object_reference(const wwiser::Object& object, const wwiser::Field& field) {
    if (field.type() != wwiser::FieldType::Tid || field.int_value() <= 0 || field.int_value() == 0xffffffff) {
        return false;
    }
    // Other Tid fields name media, game syncs, markers, and bank IDs.
    const auto name = field.name();
    if (name == "idExt" || name == "ulTargetID") {
        static constexpr std::string_view game_sync_actions[] = {
            "CAkActionSetState", "CAkActionSetSwitch", "CAkActionSetGameParameter",
            "CAkActionSetRTPC",  "CAkActionTrigger",   "CAkActionUseState",
        };
        return std::ranges::find(game_sync_actions, object.name()) == std::end(game_sync_actions);
    }
    if (name == "NodeID") {
        return field.parent() && field.parent()->name() == "NodeList";
    }
    if (name == "ulID") {
        return field.parent() && field.parent()->name() == "WwiseObjectIDext";
    }
    static constexpr std::string_view names[] = {
        "ulChildID",
        "DirectParentID",
        "ulPlayID",
        "ulNodeID",
        "ulAssociatedChildID",
        "ulLayerID",
        "ulActionID",
        "OverrideBusId",
        "BusId",
        "BusID",
        "auxID",
        "reflectionsAuxBus",
        "fxID",
        "fxID_0",
        "uFXID",
        "idDeviceShareset",
        "uAttenuationID",
        "ulStateInstanceID",
        "audioNodeId",
        "nodeID",
        "nodeId?",
        "eventID",
        "SegmentID",
        "segmentID",
        "srcID",
        "dstID",
        "uJumpToID",
    };
    return std::ranges::find(names, name) != std::end(names);
}

template <typename Visit>
void visit_references(const wwiser::Object& object, const wwiser::Node& node, const Visit& visit) {
    for (const auto& child : node.children()) {
        if (child->kind() == wwiser::NodeKind::Field) {
            const auto& field = static_cast<const wwiser::Field&>(*child);
            if (object_reference(object, field)) {
                visit(field);
            }
        } else {
            visit_references(object, *child, visit);
        }
    }
}

struct BankReferences {
    std::set<std::int64_t> objects;
    std::set<std::int64_t> media;
    std::set<ObjectReference> references;
};

BankReferences bank_references(const wwiser::Root& root) {
    BankReferences result;
    for (const auto* object : wwiser::hirc_items(root)) {
        const auto id = wwiser::Hierarchy::id(*object);
        if (!id) {
            continue;
        }
        result.objects.insert(*id);
        for (const auto& source : wwiser::Hierarchy::sources(*object)) {
            result.media.insert(source.source_id);
        }
        visit_references(*object, *object, [&](const wwiser::Field& field) {
            result.references.insert({*id, field.int_value(), std::string(field.name())});
        });
    }
    return result;
}

template <typename Set, typename Vector>
void difference(const Set& before, const Set& after, Vector& out) {
    std::ranges::set_difference(before, after, std::back_inserter(out));
}

}  // namespace

void Workspace::record_reference_changes(const wwiser::Root& before, const wwiser::Root& after, Change& change) {
    if (change.structure == StructureEdit::UnusedMediaRemoved) {
        return;
    }
    change.removed_objects.clear();
    change.detached_media.clear();
    change.added_references.clear();
    const auto old = bank_references(before);
    const auto now = bank_references(after);
    difference(old.objects, now.objects, change.removed_objects);
    difference(old.media, now.media, change.detached_media);
    difference(now.references, old.references, change.added_references);
}

void Workspace::check_references(std::vector<Issue>& issues) const {
    std::map<std::int64_t, std::size_t> removed;
    std::map<std::int64_t, std::size_t> removed_media;
    std::map<std::int64_t, std::size_t> detached;
    std::set<std::tuple<std::size_t, std::int64_t, std::string, std::int64_t>> reported;
    const auto report = [&](IssueKind kind, std::size_t index, const wwiser::Object& object,
                            const wwiser::Field& field) {
        const auto bank = bank_index(object.root()).value();
        const auto owner = wwiser::Hierarchy::id(object).value_or(0);
        const auto id = field.int_value();
        if (reported.emplace(bank, owner, field.name(), id).second) {
            const auto title = std::format("{} {} ({})", object_kind(object), owner, file_name({FileKind::Bank, bank}));
            issues.push_back(
                {.kind = kind, .change = index, .found = id, .owner = title, .field = std::string(field.name())});
        }
    };
    for (std::size_t i = 0; i < changes_.size(); ++i) {
        const auto& change = changes_[i];
        for (const auto id : change.removed_objects) {
            if (!hierarchy().object(id)) {
                removed[id] = i;
            }
        }
        for (const auto id : change.detached_media) {
            detached[id] = i;
        }
        if (change.kind == ChangeKind::Structure && change.structure == StructureEdit::UnusedMediaRemoved) {
            removed_media[change.media] = i;
        }
        if (change.kind == ChangeKind::Field && !change.block && !change.field.part &&
            (change.field_name == "sourceID" || change.field_name == "id")) {
            const auto& root = *banks_.at(change.file.index).root;
            const auto field = field_at(root, change.path);
            const auto previous = wwiser::as_int(change.original_value);
            if (field && previous && field.value() == change.value && field.field().int_value() != *previous) {
                if (field.field().name() == "sourceID" && source_of(field.field())) {
                    detached[*previous] = i;
                } else if (media_entry_of(field.field())) {
                    removed_media[*previous] = i;
                }
            }
        }
    }

    // Prefer a known removal over an unresolved reference, even if the
    // referring object was edited before the target was deleted.
    if (!removed.empty()) {
        for (const auto* root : roots()) {
            for (const auto* object : wwiser::hirc_items(*root)) {
                visit_references(*object, *object, [&](const wwiser::Field& field) {
                    if (const auto it = removed.find(field.int_value()); it != removed.end()) {
                        report(IssueKind::RemovedObjectReferenced, it->second, *object, field);
                    }
                });
            }
        }
    }
    for (std::size_t i = 0; i < changes_.size(); ++i) {
        const auto& change = changes_[i];
        if (change.file.kind != FileKind::Bank || change.kind == ChangeKind::Media) {
            continue;
        }
        const auto& root = *banks_.at(change.file.index).root;
        if (change.kind == ChangeKind::Field && !change.block && !change.field.part && change.path.object) {
            const auto field = field_at(root, change.path);
            const auto* object = hirc_object(root, *change.path.object);
            if (object && field && object_reference(*object, field.field()) && field.value() == change.value &&
                wwiser::as_int(change.original_value) != field.field().int_value() &&
                !hierarchy().object(field.field().int_value())) {
                report(IssueKind::ObjectReferenceUnresolved, i, *object, field.field());
            }
        }
        for (const auto& reference : change.added_references) {
            if (hierarchy().object(reference.target)) {
                continue;
            }
            if (const auto* object = hirc_object(root, reference.owner)) {
                visit_references(*object, *object, [&](const wwiser::Field& field) {
                    if (field.name() == reference.field && field.int_value() == reference.target) {
                        report(IssueKind::ObjectReferenceUnresolved, i, *object, field);
                    }
                });
            }
        }
    }
    for (const auto& [id, index] : removed_media) {
        if (!locate_media(id).empty()) {
            continue;
        }
        for (const auto* owner : media_owners(id)) {
            const auto bank = bank_index(owner->root()).value();
            const auto title = std::format("{} {} ({})", object_kind(*owner), wwiser::Hierarchy::id(*owner).value_or(0),
                                           file_name({FileKind::Bank, bank}));
            issues.push_back({.kind = IssueKind::RemovedMediaReferenced, .change = index, .media = id, .owner = title});
        }
    }
    for (const auto& [id, index] : detached) {
        if (!media_owners(id).empty()) {
            continue;
        }
        for (const auto& copy : locate_media(id)) {
            issues.push_back({.kind = IssueKind::UnusedMedia,
                              .change = index,
                              .media = id,
                              .owner = file_name(copy.file),
                              .unused_media = copy});
        }
    }
}

}  // namespace wq
