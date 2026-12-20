// Workspace: structure changes that cancel earlier ones. The list of
// changes keeps what differs from the files, not every step taken: a sound
// taken out of a track and put back, a point added and removed, a child
// moved to another container and back, go away.
// The cancelled changes are reverted in the step of the edit, so undo
// brings them back.

#include "core/workspace.h"

#include "core/curve_edit.h"
#include "core/variants.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>

#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace wq {
namespace {

using wwiser::LogLevel;

bool track_edit(StructureEdit edit) noexcept {
    return edit == StructureEdit::TrackChildAdded || edit == StructureEdit::TrackChildRemoved;
}

// `later` undoes `earlier`: the same sound out of the same track and back
// (or in and out), the same point added and removed, the same child moved
// back where it was.
bool undoes(const Change& earlier, const Change& later) {
    if (earlier.kind != ChangeKind::Structure || earlier.file != later.file) {
        return false;
    }
    if (earlier.structure == StructureEdit::ChildMoved && later.structure == StructureEdit::ChildMoved) {
        return earlier.object == later.object && earlier.container == later.from_container &&
               earlier.from_container == later.container;
    }
    if (track_edit(earlier.structure) && track_edit(later.structure) && earlier.structure != later.structure) {
        return earlier.container == later.container && earlier.index == later.index && earlier.object == later.object;
    }
    return earlier.structure == StructureEdit::PointAdded && later.structure == StructureEdit::PointRemoved &&
           earlier.path == later.path && earlier.index == later.index;
}

// A structure change between the pair that keeps out of its way: of another
// object, or another sound of the same track. A field change or a .wem added
// to a package isn't moved past it.
bool independent(const Change& pair, const Change& other) {
    if (other.kind != ChangeKind::Structure || other.added_media || !other.dropped.empty()) {
        return false;
    }
    if (pair.structure == StructureEdit::ChildMoved || other.structure == StructureEdit::ChildMoved) {
        const auto touched = [](const Change& change) {
            return std::array{change.container, change.from_container, change.object};
        };
        const auto mine = touched(pair);
        return std::ranges::none_of(
            touched(other), [&mine](std::int64_t id) { return id != 0 && std::ranges::find(mine, id) != mine.end(); });
    }
    if (other.container != pair.container) {
        return true;
    }
    return track_edit(pair.structure) && track_edit(other.structure) && other.object != pair.object;
}

// Switch IDs in `container_id` that play `child_id` (sorted, unique).
std::vector<std::int64_t> child_switches(const wwiser::Root& bank, std::int64_t container_id, std::int64_t child_id) {
    std::vector<std::int64_t> switches;
    const auto* container = hirc_object(bank, container_id);
    if (!container || container_kind(*container) != ContainerKind::Switch) {
        return switches;
    }
    const auto* initial = wwiser::find_object(*container, "SwitchCntrInitialValues");
    if (!initial) {
        return switches;
    }
    for (const auto* child : initial->children()) {
        if (child->kind() != wwiser::NodeKind::List || child->name() != "SwitchList") {
            continue;
        }
        for (const auto* item : child->children()) {
            if (item->kind() != wwiser::NodeKind::Object) {
                continue;
            }
            const auto& group = static_cast<const wwiser::Object&>(*item);
            const auto* id_field = wwiser::direct_field(group, "ulSwitchID");
            if (!id_field) {
                continue;
            }
            for (const auto* sub : group.children()) {
                if (sub->kind() != wwiser::NodeKind::Object || sub->name() != "NodeList") {
                    continue;
                }
                for (const auto* entry : sub->children()) {
                    if (entry->kind() == wwiser::NodeKind::Field && entry->name() == "NodeID" &&
                        static_cast<const wwiser::Field&>(*entry).int_value() == child_id) {
                        switches.push_back(id_field->int_value());
                    }
                }
            }
        }
    }
    std::ranges::sort(switches);
    const auto unique = std::ranges::unique(switches);
    switches.erase(unique.begin(), unique.end());
    return switches;
}

}  // namespace

// The bank is as it was before an earlier structure change of it: the
// changes of the bank since then cancel out. Not past a change of a .wem,
// whose bytes the bank doesn't hold.
bool Workspace::drop_cancelled(std::size_t bank) {
    const FileRef file{FileKind::Bank, bank};
    std::optional<wwiser::BankImage> now;
    std::vector<std::size_t> indices;  // of the bank, from the last
    std::size_t cancelled = 0;         // how many of them cancel out
    for (std::size_t i = changes_.size(); i-- > 0;) {
        const Change& change = changes_[i];
        if (change.file != file) {
            continue;
        }
        if (change.kind == ChangeKind::Media || change.media_id != 0) {
            break;
        }
        indices.push_back(i);
        if (change.kind == ChangeKind::Structure && change.bank_before) {
            if (!now) {
                now.emplace(*banks_[bank].root);
            }
            if (change.bank_before->same_bytes(*now)) {
                cancelled = indices.size();
            }
        }
    }
    indices.resize(cancelled);
    if (indices.empty()) {
        return false;
    }
    for (const auto index : indices) {
        for (const auto blocker : blockers(index)) {
            if (std::ranges::find(indices, blocker) == indices.end()) {
                return false;  // a change of another file waits for it
            }
        }
    }
    for (const auto index : indices) {
        revert_change(index);
    }
    log(LogLevel::Info,
        std::format("{}: the bank is as before, {} changes cancel out", file_name(file), indices.size()));
    return true;
}

// The last change of the bank undoes an earlier one, with other changes of
// the bank between that keep out of their way. The pair goes; the changes
// between stay, each with the bank as it would be without the pair: the
// edit of the last change done on the bank after each of them; a child
// moved back takes its place in the playlist again, not the last one. With
// none between, the bank is as before the pair.
bool Workspace::drop_undone(std::size_t bank) {
    const FileRef file{FileKind::Bank, bank};
    const std::size_t last = changes_.size() - 1;
    const Change& undo = changes_[last];
    std::optional<std::size_t> pair;
    std::vector<std::size_t> between;  // of the bank, the oldest first
    for (std::size_t i = last; i-- > 0;) {
        const Change& change = changes_[i];
        if (change.file != file) {
            continue;
        }
        if (undoes(change, undo)) {
            pair = i;
            break;
        }
        if (!independent(undo, change)) {
            return false;
        }
        between.insert(between.begin(), i);
    }
    if (!pair) {
        return false;
    }
    // Never drop or reorder changes that a later change outside this set depends on.
    std::vector<std::size_t> touched = between;
    touched.push_back(*pair);
    touched.push_back(last);
    for (const auto index : touched) {
        for (const auto blocker : blockers(index)) {
            if (std::ranges::find(touched, blocker) == touched.end()) {
                return false;
            }
        }
    }
    // Moving a child out of a Switch container and back under a different switch is not a no-op.
    if (undo.structure == StructureEdit::ChildMoved) {
        try {
            const auto before_pair = changes_[*pair].bank_before->parse();
            if (child_switches(*before_pair, undo.container, undo.object) !=
                child_switches(*banks_[bank].root, undo.container, undo.object)) {
                return false;
            }
        } catch (const wwiser::Error&) {
            return false;
        }
    }
    if (between.empty()) {
        revert_change(last);
        revert_change(*pair);
        log(LogLevel::Info, std::format("{}: a change undoes the one before, both go", file_name(file)));
        return true;
    }
    std::vector<std::unique_ptr<wwiser::Root>> banks;  // after each change between, without the pair
    try {
        std::optional<TrackChild> earlier;
        if (undo.structure == StructureEdit::TrackChildAdded) {
            earlier = track_child(*changes_[*pair].bank_before->parse(), undo.container, undo.index, undo.object);
        }
        for (std::size_t k = 0; k < between.size(); ++k) {
            const std::size_t next = k + 1 < between.size() ? between[k + 1] : last;
            const auto after = changes_[next].bank_before->parse();
            switch (undo.structure) {
                case StructureEdit::TrackChildAdded:
                    banks.push_back(with_track_child(*after, undo.container, undo.index, undo.object,
                                                     earlier ? &*earlier : nullptr));
                    break;
                case StructureEdit::TrackChildRemoved:
                    banks.push_back(without_track_child(*after, undo.container, undo.index, undo.object));
                    break;
                case StructureEdit::ChildMoved:
                    banks.push_back(
                        with_child_moved(*after, undo.from_container, undo.container, undo.object, undo.switch_id));
                    break;
                default: banks.push_back(without_curve_point(*after, undo.path, undo.index)); break;
            }
        }
    } catch (const wwiser::Error&) {
        return false;  // the changes between don't take the edit: they stay as they are
    }
    // The last bank must be the one there is now.
    if (!wwiser::BankImage(*banks.back()).same_bytes(wwiser::BankImage(*banks_[bank].root))) {
        return false;
    }
    if (undo.structure == StructureEdit::ChildMoved) {  // back at its place, not last in the playlist
        try {
            if (const auto place = child_place(*changes_[*pair].bank_before->parse(), undo.container, undo.object)) {
                for (auto& moved : banks) {
                    moved = with_child_at(*moved, undo.container, undo.object, *place);
                }
            }
        } catch (const wwiser::Error&) {
            return false;
        }
    }
    std::vector<Change> kept;
    for (const auto index : between) {
        kept.push_back(changes_[index]);
    }
    std::vector<std::size_t> reverted = between;
    reverted.push_back(*pair);
    reverted.push_back(last);
    std::ranges::sort(reverted, std::greater<>());
    for (const auto index : reverted) {
        revert_change(index);
    }
    for (std::size_t k = 0; k < kept.size(); ++k) {
        kept[k].bank_after.reset();
        put_bank(bank, std::move(banks[k]), std::move(kept[k]));
    }
    log(LogLevel::Info, std::format("{}: a change undoes an earlier one, both go", file_name(file)));
    return true;
}

}  // namespace wq
