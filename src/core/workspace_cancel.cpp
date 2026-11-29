// Workspace: structure changes that cancel earlier ones. The list of
// changes keeps what differs from the files, not every step taken: a sound
// taken out of a track and put back, a point added and removed, go away.
// The cancelled changes are reverted in the step of the edit, so undo
// brings them back.

#include "core/workspace.h"

#include "core/curve_edit.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>

#include <algorithm>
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
// (or in and out), the same point added and removed.
bool undoes(const Change& earlier, const Change& later) {
    if (earlier.kind != ChangeKind::Structure || earlier.file != later.file) {
        return false;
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
    if (other.container != pair.container) {
        return true;
    }
    return track_edit(pair.structure) && track_edit(other.structure) && other.object != pair.object;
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
// edit of the last change done on the bank after each of them.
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
    if (!pair || between.empty()) {
        return false;  // with none between, the bytes cancel (drop_cancelled)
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
