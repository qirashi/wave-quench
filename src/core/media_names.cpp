#include "core/media_names.h"

#include "core/event_tree.h"
#include "core/media.h"
#include "core/node_text.h"
#include "core/strings.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <format>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace wq {
namespace {

constexpr std::size_t kMaxNameBytes = 100;

// Every .wem the open files hold or stream.
std::vector<std::int64_t> known_media(const Workspace& workspace) {
    std::vector<std::int64_t> ids;
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        for (const auto& location : workspace.file_media({FileKind::Bank, i})) {
            ids.push_back(location.id);
        }
        const auto streamed = streamed_media(*workspace.banks()[i].root);
        ids.insert(ids.end(), streamed.begin(), streamed.end());
    }
    for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
        for (const auto& location : workspace.file_media({FileKind::Package, i})) {
            ids.push_back(location.id);
        }
    }
    for (const auto& media : workspace.media_files()) {
        ids.push_back(media.id);
    }
    return ids;
}

void add_source_names(const Workspace& workspace, std::unordered_map<std::int64_t, std::string>& names) {
    for (const auto id : known_media(workspace)) {
        if (auto name = source_file_name(workspace.names(), id); !name.empty()) {
            names.emplace(id, std::move(name));
        }
    }
}

void add_owner_names(const Workspace& workspace, std::unordered_map<std::int64_t, std::string>& names) {
    for (const auto id : known_media(workspace)) {
        if (names.contains(id)) {
            continue;
        }
        for (const auto* owner : workspace.media_owners(id)) {
            if (auto name = last_part(object_name(*owner)); !name.empty()) {
                names.emplace(id, std::move(name));
                break;
            }
        }
    }
}

void add_event_names(const Workspace& workspace, std::unordered_map<std::int64_t, std::string>& names) {
    std::vector<std::pair<std::string, const wwiser::Object*>> events;
    for (const auto* event : workspace.hierarchy().events()) {
        if (auto name = last_part(object_name(*event)); !name.empty()) {
            events.emplace_back(std::move(name), event);
        }
    }
    std::ranges::sort(events, {}, &std::pair<std::string, const wwiser::Object*>::first);
    for (const auto& [name, event] : events) {
        for (const auto id : event_media(workspace.hierarchy(), *event)) {
            names.emplace(id, name);
        }
    }
}

bool forbidden(unsigned char c) {
    return c < 0x20 || std::string_view("<>:\"/\\|?*").find(static_cast<char>(c)) != std::string_view::npos;
}

// Cut at a character boundary of UTF-8.
std::string shortened(std::string text) {
    if (text.size() <= kMaxNameBytes) {
        return text;
    }
    std::size_t end = kMaxNameBytes;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) {
        --end;
    }
    text.resize(end);
    return text;
}

std::string_view fallback_source_wav(const wwiser::Names* names, std::int64_t id) {
    constexpr std::string_view kWav = ".wav";
    const wwiser::NameRow* row = names ? names->row(id) : nullptr;
    if (!row) {
        return {};
    }
    // Another name of the same id (an event of the report) may come first.
    if (row->guidname) {
        const std::string_view candidate(*row->guidname);
        if (candidate.size() > kWav.size() && lowercase(candidate.substr(candidate.size() - kWav.size())) == kWav) {
            return candidate;
        }
    }
    for (const std::string_view candidate : row->guidnames) {
        if (candidate.size() > kWav.size() && lowercase(candidate.substr(candidate.size() - kWav.size())) == kWav) {
            return candidate;
        }
    }
    return {};
}

bool reserved_windows_name(std::string_view name) {
    auto stem = lowercase(name.substr(0, name.find('.')));
    const auto last = stem.find_last_not_of(' ');
    stem.resize(last == std::string::npos ? 0 : last + 1);
    return stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" || stem == "conin$" || stem == "conout$" ||
           (stem.size() == 4 && (stem.starts_with("com") || stem.starts_with("lpt")) && stem.back() >= '0' &&
            stem.back() <= '9');
}

std::string safe_path_component(std::string_view part) {
    std::string clean = safe_file_name(part);
    if (clean.empty()) {
        return {};
    }
    if (reserved_windows_name(clean)) {
        clean.insert(clean.begin(), '_');
    }
    return clean;
}

}  // namespace

std::unordered_map<std::int64_t, std::string> media_names(const Workspace& workspace) {
    std::unordered_map<std::int64_t, std::string> names;
    add_source_names(workspace, names);
    add_owner_names(workspace, names);
    add_event_names(workspace, names);
    return names;
}

std::string source_file_name(const wwiser::Names* names, std::int64_t id) {
    constexpr std::string_view kWav = ".wav";
    const wwiser::NameRow* row = names ? names->row(id) : nullptr;
    if (!row) {
        return {};
    }
    // Another name of the same id (an event of the report) may come first.
    std::vector<std::string_view> candidates;
    if (row->guidname) {
        candidates.emplace_back(*row->guidname);
    }
    candidates.insert(candidates.end(), row->guidnames.begin(), row->guidnames.end());
    for (const std::string_view candidate : candidates) {
        std::string name = last_part(std::string(candidate));
        if (name.size() > kWav.size() && lowercase(std::string_view(name).substr(name.size() - kWav.size())) == kWav) {
            name.resize(name.size() - kWav.size());
            return name;
        }
    }
    return {};
}

std::filesystem::path source_file_path(const wwiser::Names* names, std::int64_t id, std::string_view language) {
    constexpr std::string_view kWav = ".wav";
    std::string_view raw = names ? names->source_wav(id, language) : std::string_view{};
    if (raw.empty()) {
        raw = fallback_source_wav(names, id);
    }
    if (raw.size() <= kWav.size() || lowercase(raw.substr(raw.size() - kWav.size())) != kWav) {
        return {};
    }
    std::string normalized(raw.substr(0, raw.size() - kWav.size()));
    std::ranges::replace(normalized, '\\', '/');

    std::vector<std::string_view> parts;
    std::size_t pos = 0;
    while (pos <= normalized.size()) {
        const std::size_t slash = normalized.find('/', pos);
        const std::size_t end = slash == std::string::npos ? normalized.size() : slash;
        if (end > pos) {
            parts.push_back(std::string_view(normalized).substr(pos, end - pos));
        }
        if (slash == std::string::npos) {
            break;
        }
        pos = slash + 1;
    }
    if (parts.empty()) {
        return {};
    }
    const auto is_skip = [](std::string_view seg) {
        return seg.empty() || seg == "." || seg == ".." ||
               (seg.size() == 2 && seg[1] == ':' &&
                ((seg[0] >= 'a' && seg[0] <= 'z') || (seg[0] >= 'A' && seg[0] <= 'Z')));
    };
    const std::string_view raw_stem = parts.back();
    if (is_skip(raw_stem)) {
        return {};
    }
    const std::string stem = safe_path_component(raw_stem);
    if (stem.empty()) {
        return {};
    }
    std::filesystem::path result;
    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
        const std::string_view seg = parts[i];
        if (is_skip(seg)) {
            continue;
        }
        if (const std::string clean = safe_path_component(seg); !clean.empty()) {
            result /= wwiser::utf8_to_path(clean);
        }
    }
    result /= wwiser::utf8_to_path(stem);
    return result;
}

std::string safe_file_name(std::string_view name) {
    std::string clean;
    for (const char c : name) {
        clean += forbidden(static_cast<unsigned char>(c)) ? '_' : c;
    }
    clean = shortened(std::move(clean));
    // Windows drops trailing dots and spaces.
    while (!clean.empty() && (clean.back() == '.' || clean.back() == ' ')) {
        clean.pop_back();
    }
    return clean;
}

bool valid_file_component(std::string_view name) {
    return !name.empty() && name == safe_file_name(name) && !reserved_windows_name(name);
}

std::string media_file_stem(std::int64_t id, std::string_view name) {
    const std::string clean = safe_file_name(name);
    return clean.empty() ? std::to_string(id) : std::format("{} [{}]", clean, id);
}

std::string last_part(std::string name) {
    const auto slash = name.find_last_of("\\/");
    return slash == std::string::npos ? name : name.substr(slash + 1);
}

std::vector<std::int64_t> event_media(const wwiser::Hierarchy& hierarchy, const wwiser::Object& event) {
    std::vector<std::int64_t> media;
    std::unordered_set<const wwiser::Object*> seen;
    std::vector<EventNode> pending{{&event, std::nullopt}};
    while (!pending.empty()) {
        const EventNode node = std::move(pending.back());
        pending.pop_back();
        if (node.media) {
            media.push_back(node.media->source_id);
            continue;
        }
        if (!seen.insert(node.object).second) {
            continue;
        }
        for (auto& child : event_children(hierarchy, node)) {
            pending.push_back(std::move(child));
        }
    }
    return media;
}

}  // namespace wq
