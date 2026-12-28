#include "core/history.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace wq {
namespace {

std::size_t add_change_memory(const Change& change, std::unordered_set<const void*>& seen_images,
                              std::unordered_set<const void*>& seen_bytes) {
    std::size_t size = 0;
    for (const auto& image : {change.bank_before, change.bank_after}) {
        if (image && seen_images.insert(image.get()).second) {
            size += image->memory_size();
        }
    }
    for (const SharedBytes* buffer : {&change.original, &change.replacement, &change.stored}) {
        if (const void* id = buffer->identity(); id && seen_bytes.insert(id).second) {
            size += buffer->size();
        }
    }
    return size;
}

std::size_t add_opt_change_memory(const std::optional<Change>& change, std::unordered_set<const void*>& seen_images,
                                  std::unordered_set<const void*>& seen_bytes) {
    return change ? add_change_memory(*change, seen_images, seen_bytes) : 0;
}

std::size_t add_step_memory(const HistoryStep& step, std::unordered_set<const void*>& seen_images,
                            std::unordered_set<const void*>& seen_bytes) {
    std::size_t size = 0;
    for (const auto& edit : step.edits) {
        size += add_opt_change_memory(edit.before, seen_images, seen_bytes);
        size += add_opt_change_memory(edit.after, seen_images, seen_bytes);
    }
    return size;
}

const Change* structure_change(const ChangeEdit& edit) {
    for (const auto& change : {&edit.before, &edit.after}) {
        if (*change && (*change)->kind == ChangeKind::Structure) {
            return &**change;
        }
    }
    return nullptr;
}

}  // namespace

bool HistoryStep::structure() const noexcept {
    return std::ranges::any_of(edits, [](const ChangeEdit& edit) { return structure_change(edit) != nullptr; });
}

bool HistoryStep::property_structure() const noexcept {
    return std::ranges::all_of(edits, [](const ChangeEdit& edit) {
        const auto compatible = [](const std::optional<Change>& change) {
            return !change || change->kind == ChangeKind::Field ||
                   (change->kind == ChangeKind::Structure && is_property_edit(change->structure));
        };
        return compatible(edit.before) && compatible(edit.after);
    });
}

std::int64_t HistoryStep::container() const noexcept {
    for (const auto& edit : edits) {
        if (const Change* change = structure_change(edit)) {
            return change->container;
        }
    }
    return 0;
}

std::size_t HistoryStep::memory() const noexcept {
    std::unordered_set<const void*> seen_images;
    std::unordered_set<const void*> seen_bytes;
    return add_step_memory(*this, seen_images, seen_bytes);
}

std::size_t History::memory() const noexcept {
    std::unordered_set<const void*> seen_images;
    std::unordered_set<const void*> seen_bytes;
    if (live_) {
        for (const auto& change : *live_) {
            (void)add_change_memory(change, seen_images, seen_bytes);
        }
    }
    std::size_t total = 0;
    for (const auto& step : redo_) {
        total += add_step_memory(step, seen_images, seen_bytes);
    }
    for (const auto& step : undo_) {
        total += add_step_memory(step, seen_images, seen_bytes);
    }
    return total;
}

void History::end() noexcept {
    if (--depth_ > 0 || recording_.edits.empty()) {
        return;
    }
    undo_.push_back(std::exchange(recording_, {}));
    redo_.clear();
    limit();
}

void History::record(ChangeEdit edit) {
    if (depth_ > 0) {
        recording_.edits.push_back(std::move(edit));
    }
}

std::optional<HistoryStep> History::take_undo() {
    if (undo_.empty()) {
        return std::nullopt;
    }
    auto step = std::move(undo_.back());
    undo_.pop_back();
    return step;
}

std::optional<HistoryStep> History::take_redo() {
    if (redo_.empty()) {
        return std::nullopt;
    }
    auto step = std::move(redo_.back());
    redo_.pop_back();
    return step;
}

void History::add_undo(HistoryStep step) {
    undo_.push_back(std::move(step));
    limit();
}

void History::add_redo(HistoryStep step) {
    redo_.push_back(std::move(step));
}

void History::clear() noexcept {
    undo_.clear();
    redo_.clear();
}

std::vector<Change*> History::changes() {
    std::vector<Change*> found;
    for (auto* steps : {&undo_, &redo_}) {
        for (auto& step : *steps) {
            for (auto& edit : step.edits) {
                for (auto* change : {&edit.before, &edit.after}) {
                    if (*change) {
                        found.push_back(&**change);
                    }
                }
            }
        }
    }
    return found;
}

// The oldest steps go first; the redo steps stay, they are the newest.
void History::limit() {
    std::unordered_set<const void*> seen_images;
    std::unordered_set<const void*> seen_bytes;
    if (live_) {
        for (const auto& change : *live_) {
            (void)add_change_memory(change, seen_images, seen_bytes);
        }
    }
    std::size_t memory = 0;
    for (const auto& step : redo_) {
        memory += add_step_memory(step, seen_images, seen_bytes);
    }
    std::size_t keep = 0;
    for (auto it = undo_.rbegin(); it != undo_.rend(); ++it) {
        memory += add_step_memory(*it, seen_images, seen_bytes);
        if (keep == kMaxSteps || (keep > 0 && memory > kMaxMemory)) {
            break;
        }
        ++keep;
    }
    undo_.erase(undo_.begin(), undo_.end() - static_cast<std::ptrdiff_t>(keep));
}

}  // namespace wq
