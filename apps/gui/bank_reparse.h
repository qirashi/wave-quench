#pragma once

#include "target.h"

#include "core/workspace.h"

#include <unordered_map>

namespace wq::gui {

// The caller keeps the previous banks alive while the views replace their references.
// Property edits keep the file list and the HIRC objects, but may reparse the banks.
class BankReparse {
public:
    BankReparse(std::span<const std::shared_ptr<const wwiser::Root>> previous, std::span<const wq::BankFile> current)
        : previous_(previous.begin(), previous.end()) {
        if (previous.size() != current.size()) {
            compatible_ = false;
            return;
        }
        for (std::size_t i = 0; i < previous.size(); ++i) {
            const auto* old = previous[i].get();
            const auto* replacement = current[i].root.get();
            if (old != replacement && !match(*old, *replacement)) {
                compatible_ = false;
                return;
            }
        }
    }

    bool compatible() const { return compatible_; }
    const std::vector<std::shared_ptr<const wwiser::Root>>& previous_roots() const noexcept { return previous_; }

    const wwiser::Object* object(const wwiser::Object* object) const {
        const auto found = objects_.find(object);
        return found == objects_.end() ? object : found->second;
    }

    void rebind(Target& target) const {
        if (const auto found = banks_.find(target.bank); found != banks_.end()) {
            target.bank = found->second;
        }
        target.object = object(target.object);
    }

private:
    bool match(const wwiser::Root& old, const wwiser::Root& replacement) {
        banks_.emplace(&old, &replacement);
        std::unordered_map<std::int64_t, const wwiser::Object*> by_id;
        for (const auto* item : wwiser::hirc_items(replacement)) {
            const auto id = wwiser::Hierarchy::id(*item);
            if (!id || !by_id.emplace(*id, item).second) {
                return false;
            }
        }
        for (const auto* item : wwiser::hirc_items(old)) {
            const auto id = wwiser::Hierarchy::id(*item);
            const auto found = id ? by_id.find(*id) : by_id.end();
            if (found == by_id.end() || item->name() != found->second->name()) {
                return false;
            }
            objects_.emplace(item, found->second);
            by_id.erase(found);
        }
        return by_id.empty();
    }

    bool compatible_ = true;
    std::vector<std::shared_ptr<const wwiser::Root>> previous_;
    std::unordered_map<const wwiser::Root*, const wwiser::Root*> banks_;
    std::unordered_map<const wwiser::Object*, const wwiser::Object*> objects_;
};

}  // namespace wq::gui
