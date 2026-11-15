#include "core/event_groups.h"

#include "core/strings.h"

#include <algorithm>
#include <array>
#include <map>

namespace wq {
namespace {

constexpr std::size_t kMaxDepth = 3;

// Verbs that start event names and say nothing of what sounds.
constexpr std::array<std::string_view, 7> kVerbs{"play", "stop", "pause", "resume", "ev", "evt", "event"};

std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = std::min(text.find(separator, start), text.size());
        if (end > start) {
            parts.push_back(text.substr(start, end - start));
        }
        start = end + 1;
    }
    return parts;
}

bool is_verb(std::string_view part) {
    const std::string lower = lowercase(part);
    return std::ranges::find(kVerbs, lower) != kVerbs.end();
}

// The parts of a name that may name folders: without a leading verb and the
// last part.
std::vector<std::string_view> folder_parts(std::string_view name) {
    std::vector<std::string_view> parts = split(name, '_');
    if (parts.size() > 1 && is_verb(parts.front())) {
        parts.erase(parts.begin());
    }
    if (!parts.empty()) {
        parts.pop_back();
    }
    return parts;
}

class NameGrouping {
public:
    NameGrouping(std::span<const std::string> names, std::size_t min_events)
        : min_events_(std::max<std::size_t>(min_events, 1)), folders_(names.size()) {
        parts_.reserve(names.size());
        for (const auto& name : names) {
            parts_.push_back(folder_parts(name));
        }
    }

    std::vector<FolderPath> run() {
        std::vector<std::size_t> all(parts_.size());
        for (std::size_t i = 0; i < all.size(); ++i) {
            all[i] = i;
        }
        group(all, 0, {});
        return std::move(folders_);
    }

private:
    struct Members {
        std::string label;  // as the first name spells it
        std::vector<std::size_t> names;
    };

    std::string key(std::size_t name, std::size_t part) const {
        return part < parts_[name].size() ? lowercase(parts_[name][part]) : std::string();
    }

    // The names of a level by their part at `part`; names without it are left out.
    std::map<std::string, Members> by_part(const std::vector<std::size_t>& names, std::size_t part) const {
        std::map<std::string, Members> groups;
        for (const std::size_t name : names) {
            if (part >= parts_[name].size()) {
                continue;
            }
            auto& members = groups[key(name, part)];
            if (members.names.empty()) {
                members.label = std::string(parts_[name][part]);
            }
            members.names.push_back(name);
        }
        return groups;
    }

    // Joins the next parts while every name of the folder has the same one.
    std::size_t join_shared(Members& members, std::size_t part) const {
        for (;; ++part) {
            const std::string next = key(members.names.front(), part);
            if (next.empty() || std::ranges::any_of(members.names, [&](std::size_t name) {
                    return key(name, part) != next;
                })) {
                return part;
            }
            members.label += '_';
            members.label += parts_[members.names.front()][part];
        }
    }

    void group(const std::vector<std::size_t>& names, std::size_t part, const FolderPath& path) {
        if (path.size() >= kMaxDepth) {
            return;
        }
        for (auto& [key, members] : by_part(names, part)) {
            if (members.names.size() < min_events_) {
                continue;
            }
            if (members.names.size() == names.size()) {
                group(members.names, part + 1, path);  // shared by all: no folder of its own
                continue;
            }
            const std::size_t next = join_shared(members, part + 1);
            FolderPath inner = path;
            inner.push_back(members.label);
            for (const std::size_t name : members.names) {
                folders_[name] = inner;
            }
            group(members.names, next, inner);
        }
    }

    std::size_t min_events_;
    std::vector<std::vector<std::string_view>> parts_;
    std::vector<FolderPath> folders_;
};

}  // namespace

FolderPath folders_of_object_path(std::string_view object_path) {
    FolderPath folders;
    for (const auto part : split(object_path, '\\')) {
        folders.emplace_back(part);
    }
    if (!folders.empty()) {
        folders.pop_back();  // the event
    }
    if (!folders.empty() && lowercase(folders.front()) == "events") {
        folders.erase(folders.begin());
    }
    return folders;
}

std::vector<FolderPath> folders_by_name(std::span<const std::string> names, std::size_t min_events) {
    return NameGrouping(names, min_events).run();
}

}  // namespace wq
