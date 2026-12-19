#include "core/history.h"

#include <algorithm>
#include <utility>

namespace wq {
namespace {

std::size_t image_memory(const std::optional<Change>& change) {
    if (!change) {
        return 0;
    }
    std::size_t size = 0;
    for (const auto& image : {change->bank_before, change->bank_after}) {
        size += image ? image->memory_size() : 0;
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
    std::size_t size = 0;
    for (const auto& edit : edits) {
        size += image_memory(edit.before) + image_memory(edit.after);
    }
    return size;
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
    std::size_t memory = 0;
    for (const auto& step : redo_) {
        memory += step.memory();
    }
    std::size_t keep = 0;
    for (auto it = undo_.rbegin(); it != undo_.rend(); ++it) {
        memory += it->memory();
        if (keep == kMaxSteps || (keep > 0 && memory > kMaxMemory)) {
            break;
        }
        ++keep;
    }
    undo_.erase(undo_.begin(), undo_.end() - static_cast<std::ptrdiff_t>(keep));
}

}  // namespace wq
