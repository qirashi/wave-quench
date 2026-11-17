#include "core/replace_matching.h"

#include "core/media_names.h"
#include "core/node_text.h"
#include "core/strings.h"

#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <iterator>
#include <limits>
#include <map>
#include <ranges>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace wq {
namespace {

constexpr std::size_t kMaxIdDigits = 10;  // 4294967295

std::optional<std::int64_t> parse_id(std::string_view digits) {
    if (digits.empty() || digits.size() > kMaxIdDigits ||
        !std::ranges::all_of(digits, [](unsigned char c) { return std::isdigit(c) != 0; })) {
        return std::nullopt;
    }
    std::uint64_t id = 0;
    std::from_chars(digits.data(), digits.data() + digits.size(), id);
    if (id == 0 || id > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(id);
}

// A name as a file of extraction has it.
std::string name_key(const std::string& name) {
    return lowercase(safe_file_name(last_part(name)));
}

struct Named {
    std::string name;  // as in the banks
    std::vector<std::int64_t> media;
};

void add_named(std::unordered_map<std::string, Named>& index, const std::string& name,
               std::span<const std::int64_t> media) {
    const std::string key = name_key(name);
    if (key.empty()) {
        return;
    }
    auto& entry = index[key];
    if (entry.name.empty()) {
        entry.name = last_part(name);
    }
    for (const auto id : media) {
        if (std::ranges::find(entry.media, id) == entry.media.end()) {
            entry.media.push_back(id);
        }
    }
}

// Events and objects with sources by their names, .wem by their source files.
struct NameIndex {
    std::unordered_map<std::string, Named> events;
    std::unordered_map<std::string, Named> objects;
    std::unordered_map<std::string, Named> sources;
};

using Copies = std::unordered_map<std::int64_t, std::vector<const wwiser::Object*>>;

// The copies of each object in the banks: the banks of each language repeat
// its voices.
Copies object_copies(const wwiser::Hierarchy& hierarchy) {
    Copies copies;
    for (const auto* object : hierarchy.objects()) {
        if (const auto id = wwiser::Hierarchy::id(*object)) {
            copies[*id].push_back(object);
        }
    }
    return copies;
}

// What the play actions of an event play, not what it stops. The hierarchy
// links one copy of a voice (of the voice language if it's chosen); without
// one the event plays the voice of every language.
std::vector<std::int64_t> event_media(const Workspace& workspace, const Copies& copies, const wwiser::Object& event) {
    std::vector<std::int64_t> media;
    for (const auto& source : workspace.hierarchy().media(event)) {
        media.push_back(source.source_id);
        const auto owner = source.owner ? wwiser::Hierarchy::id(*source.owner) : std::nullopt;
        if (!source.language_specific || workspace.voice_language() || !owner || !copies.contains(*owner)) {
            continue;
        }
        for (const auto* copy : copies.at(*owner)) {
            for (const auto& other : wwiser::Hierarchy::sources(*copy)) {
                media.push_back(other.source_id);
            }
        }
    }
    return media;
}

NameIndex index_names(const Workspace& workspace) {
    NameIndex index;
    const auto& hierarchy = workspace.hierarchy();
    const Copies copies = object_copies(hierarchy);
    for (const auto* event : hierarchy.events()) {
        if (const auto name = object_name(*event); !name.empty()) {
            add_named(index.events, name, event_media(workspace, copies, *event));
        }
    }
    for (const auto* object : hierarchy.objects()) {
        const auto sources = wwiser::Hierarchy::sources(*object);
        if (sources.empty()) {
            continue;
        }
        std::vector<std::int64_t> media;
        for (const auto& source : sources) {
            media.push_back(source.source_id);
            add_named(index.sources, source_file_name(workspace.names(), source.source_id),
                      std::span(&source.source_id, 1));
        }
        if (const auto name = object_name(*object); !name.empty()) {
            add_named(index.objects, name, media);
        }
    }
    return index;
}

bool is_open(const Workspace& workspace, std::int64_t id) {
    return !workspace.locate_media(id).empty();
}

bool in_voice_language(const Workspace& workspace, std::int64_t id) {
    return std::ranges::any_of(workspace.locate_media(id),
                               [&workspace](const MediaLocation& copy) { return workspace.in_voice_language(copy); });
}

// The voice language picks among the languages of a name's .wem; a name
// with none in it keeps them all.
void keep_voice_language(const Workspace& workspace, std::vector<std::int64_t>& media) {
    if (std::ranges::any_of(media, [&workspace](std::int64_t id) { return in_voice_language(workspace, id); })) {
        std::erase_if(media, [&workspace](std::int64_t id) { return !in_voice_language(workspace, id); });
    }
}

// 0 if a copy is SFX, else the language of the first copy.
std::uint32_t media_language(const Workspace& workspace, std::int64_t id) {
    const auto copies = workspace.locate_media(id);
    const auto languages = copies | std::views::transform([&workspace](const MediaLocation& copy) {
                               return workspace.copy_language(copy);
                           });
    if (copies.empty() || std::ranges::find(languages, 0u) != languages.end()) {
        return 0;
    }
    return languages.front();
}

// Several .wem of one language, as variations are; one in each language is
// a voice in all of them.
bool several_in_a_language(const Workspace& workspace, std::span<const std::int64_t> media) {
    std::map<std::uint32_t, std::size_t> counts;
    for (const auto id : media) {
        if (++counts[media_language(workspace, id)] > 1) {
            return true;
        }
    }
    return false;
}

// What one file replaces before files are compared with each other.
struct Found {
    std::vector<FileMatch> matches;
    std::optional<FileMiss> miss;
};

Found find_by_id(const Workspace& workspace, const std::filesystem::path& file, std::int64_t id) {
    if (is_open(workspace, id)) {
        return {{{file, id, MatchKind::Id, {}}}, std::nullopt};
    }
    const auto reason = workspace.media_owners(id).empty() ? MissReason::UnknownId : MissReason::NotLoaded;
    return {{}, FileMiss{file, reason, MatchKind::Id, {}, {id}}};
}

Found find_by_name(const Workspace& workspace, const NameIndex& index, const std::filesystem::path& file,
                   const std::string& stem, bool every_media) {
    const std::string key = lowercase(stem);
    const std::array<std::pair<MatchKind, const std::unordered_map<std::string, Named>*>, 3> kinds{
        {{MatchKind::Event, &index.events}, {MatchKind::Object, &index.objects}, {MatchKind::Source, &index.sources}}};
    const auto by_kind = std::ranges::find_if(kinds, [&key](const auto& kind) { return kind.second->contains(key); });
    if (by_kind == kinds.end()) {
        return {{}, FileMiss{file, MissReason::UnknownName, MatchKind::Event, {}, {}}};
    }
    const MatchKind kind = by_kind->first;
    const Named& entry = by_kind->second->at(key);
    std::vector<std::int64_t> open;
    std::ranges::copy_if(entry.media, std::back_inserter(open),
                         [&workspace](std::int64_t id) { return is_open(workspace, id); });
    if (open.empty()) {
        return {{}, FileMiss{file, MissReason::NotLoaded, kind, entry.name, entry.media}};
    }
    keep_voice_language(workspace, open);
    if (several_in_a_language(workspace, open) && !every_media) {
        return {{}, FileMiss{file, MissReason::SeveralMedia, kind, entry.name, open}};
    }
    Found found;
    for (const auto id : open) {
        found.matches.push_back({file, id, kind, entry.name});
    }
    return found;
}

// Several files of one .wem: the only one by id wins, the rest replace
// nothing. The losers of a file of several .wem lose only that .wem.
void settle_conflicts(std::vector<FileMatch>& matches, std::vector<FileMiss>& misses) {
    std::map<std::int64_t, std::vector<std::size_t>> by_id;
    for (std::size_t i = 0; i < matches.size(); ++i) {
        by_id[matches[i].id].push_back(i);
    }
    std::vector<bool> drop(matches.size(), false);
    for (const auto& [id, rivals] : by_id) {
        if (rivals.size() < 2) {
            continue;
        }
        const auto by_id_count = std::ranges::count_if(
            rivals, [&matches](std::size_t i) { return matches[i].kind == MatchKind::Id; });
        for (const auto i : rivals) {
            const bool winner = by_id_count == 1 && matches[i].kind == MatchKind::Id;
            if (!winner) {
                drop[i] = true;
                misses.push_back({matches[i].file, MissReason::SeveralFiles, matches[i].kind, matches[i].name, {id}});
            }
        }
    }
    std::vector<FileMatch> kept;
    for (std::size_t i = 0; i < matches.size(); ++i) {
        if (!drop[i]) {
            kept.push_back(std::move(matches[i]));
        }
    }
    matches = std::move(kept);
}

}  // namespace

std::optional<std::int64_t> id_in_stem(std::string_view stem) {
    if (auto id = parse_id(stem)) {
        return id;
    }
    if (!stem.ends_with(']')) {
        return std::nullopt;
    }
    const auto open = stem.rfind('[');
    if (open == std::string_view::npos) {
        return std::nullopt;
    }
    return parse_id(stem.substr(open + 1, stem.size() - open - 2));
}

MatchPlan match_files(const Workspace& workspace, std::span<const std::filesystem::path> files, bool every_media) {
    std::optional<NameIndex> names;  // built for the first file without an id
    MatchPlan plan;
    for (const auto& file : files) {
        const std::string stem = wwiser::path_to_utf8(file.stem());
        Found found;
        if (const auto id = id_in_stem(stem)) {
            found = find_by_id(workspace, file, *id);
        } else {
            if (!names) {
                names = index_names(workspace);
            }
            found = find_by_name(workspace, *names, file, stem, every_media);
        }
        plan.matches.insert(plan.matches.end(), found.matches.begin(), found.matches.end());
        if (found.miss) {
            plan.misses.push_back(std::move(*found.miss));
        }
    }
    settle_conflicts(plan.matches, plan.misses);
    const auto by_file = [](const auto& a, const auto& b) { return std::tie(a.file, a.id) < std::tie(b.file, b.id); };
    std::ranges::sort(plan.matches, by_file);
    std::ranges::sort(plan.misses, [](const FileMiss& a, const FileMiss& b) { return a.file < b.file; });
    return plan;
}

}  // namespace wq
