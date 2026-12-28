#pragma once

#include "core/changes.h"

#include <cstddef>
#include <optional>
#include <vector>

// The undo history of a workspace. A step is what one edit did to the list
// of changes (Workspace::changes): changes added, removed or changed in
// place. Undo puts the list and the files back as they were before it, redo
// does the step again. A new edit drops the steps to redo.

namespace wq {

// `before` became `after` at `index` of the changes; no `before`: added,
// no `after`: removed.
struct ChangeEdit {
    std::size_t index = 0;
    std::optional<Change> before;
    std::optional<Change> after;
};

// What undo or redo did, for the views.
struct StepSummary {
    bool structure = false;      // a bank was parsed again: pointers into it are stale
    std::int64_t container = 0;  // the object a structure step changed, 0 if none
    bool property_structure = false;  // only property bundles or effect parameters were reparsed
};

struct HistoryStep {
    std::vector<ChangeEdit> edits;

    bool property_structure() const noexcept;
    bool structure() const noexcept;  // a bank is parsed again to undo or redo it
    // The object a structure step changed, to show after undo or redo; 0 if none.
    std::int64_t container() const noexcept;
    // Memory of the banks it keeps as bytes.
    std::size_t memory() const noexcept;
};

class History {
public:
    // Older steps are dropped past either limit: a step of a big bank can
    // keep megabytes of it.
    static constexpr std::size_t kMaxSteps = 100;
    static constexpr std::size_t kMaxMemory = std::size_t{512} << 20;

    // Edits between begin() and the matching end() make one step; nested
    // pairs join the outer one. A step without edits is dropped.
    void begin() noexcept { ++depth_; }
    void end() noexcept;
    void record(ChangeEdit edit);

    bool can_undo() const noexcept { return !undo_.empty(); }
    bool can_redo() const noexcept { return !redo_.empty(); }
    std::size_t undo_count() const noexcept { return undo_.size(); }
    std::size_t redo_count() const noexcept { return redo_.size(); }
    std::size_t memory() const noexcept;
    void set_live_changes(const std::vector<Change>* live) noexcept { live_ = live; }
    std::optional<HistoryStep> take_undo();
    std::optional<HistoryStep> take_redo();
    void add_undo(HistoryStep step);  // after redo
    void add_redo(HistoryStep step);  // after undo
    void clear() noexcept;

    // Every change the steps keep (to read their banks into memory before
    // a file is replaced).
    std::vector<Change*> changes();

private:
    void limit();

    std::vector<HistoryStep> undo_;
    std::vector<HistoryStep> redo_;
    HistoryStep recording_;
    int depth_ = 0;
    const std::vector<Change>* live_ = nullptr;
};

// begin() now and end() when it goes: an edit that fails half way keeps the
// part it did, and its step.
class EditStep {
public:
    explicit EditStep(History& history) noexcept : history_(history) { history_.begin(); }
    ~EditStep() { history_.end(); }
    EditStep(const EditStep&) = delete;
    EditStep& operator=(const EditStep&) = delete;

private:
    History& history_;
};

}  // namespace wq
