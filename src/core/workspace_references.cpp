#include "core/workspace.h"

#include "core/media.h"
#include "core/media_checks.h"
#include "core/node_text.h"
#include "core/parallel.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace wq {
namespace {

constexpr std::int64_t kInvalidId = 0xffffffff;
constexpr std::size_t kChunkHeaderSize = 8;
constexpr std::uint32_t kAncientDataMaxVersion = 26;

bool object_reference(const wwiser::Object& object, const wwiser::Field& field) {
    if (field.type() != wwiser::FieldType::Tid || field.int_value() <= 0 || field.int_value() == kInvalidId) {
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
        for (const auto id : referenced_media(*object)) {
            result.media.insert(id);
        }
        const auto id = wwiser::Hierarchy::id(*object);
        if (!id) {
            continue;
        }
        result.objects.insert(*id);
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

bool valid_media_id(std::int64_t id) noexcept {
    return id > 0 && id != kInvalidId;
}

bool languages_compatible(std::uint32_t a, std::uint32_t b) noexcept {
    return a == 0 || b == 0 || a == b;
}

bool languages_include_compatible(std::span<const std::uint32_t> langs, std::uint32_t target) noexcept {
    return std::ranges::any_of(langs, [target](std::uint32_t lang) { return languages_compatible(lang, target); });
}

std::uint32_t root_language(const wwiser::Root& root) {
    const auto language = static_cast<std::uint32_t>(root.lang());
    return language == wwiser::fnv::hash("sfx") ? 0 : language;
}

bool has_open_media_owner(const Workspace& workspace, std::int64_t id, std::uint32_t copy_lang) {
    for (const auto* owner : workspace.media_owners(id)) {
        if (languages_compatible(workspace.bank_language(owner->root()), copy_lang)) {
            return true;
        }
    }
    return false;
}

std::uint32_t byte_swapped(std::uint32_t value) noexcept {
    return (value >> 24) | ((value >> 8) & 0xFF00u) | ((value << 8) & 0xFF0000u) | (value << 24);
}

std::uint32_t read_u32(std::span<const std::uint8_t> bytes, std::size_t offset, bool big_endian) noexcept {
    const std::uint32_t b0 = bytes[offset];
    const std::uint32_t b1 = bytes[offset + 1];
    const std::uint32_t b2 = bytes[offset + 2];
    const std::uint32_t b3 = bytes[offset + 3];
    return big_endian ? (b0 << 24) | (b1 << 16) | (b2 << 8) | b3 : b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
}

bool tag_equals(std::span<const std::uint8_t> bytes, std::size_t offset, const char (&tag)[5]) noexcept {
    return std::memcmp(bytes.data() + offset, tag, 4) == 0;
}

// Walks top-level Wwise chunks and skips the DATA chunk payload. Falls back to
// scanning all bytes if chunk headers cannot be walked or the bank is ancient.
std::vector<std::span<const std::uint8_t>> non_data_slices(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < kChunkHeaderSize + 4 || !tag_equals(bytes, 0, "BKHD")) {
        return {bytes};
    }
    const bool big_endian = read_u32(bytes, 4, false) > read_u32(bytes, 4, true);
    const auto version = read_u32(bytes, kChunkHeaderSize, big_endian);
    if ((version & 0x0FFFF000u) == 0 && version <= kAncientDataMaxVersion) {
        return {bytes};
    }
    std::vector<std::span<const std::uint8_t>> slices;
    std::size_t slice_start = 0;
    std::size_t position = 0;
    while (position + kChunkHeaderSize <= bytes.size()) {
        const std::size_t start = position + kChunkHeaderSize;
        const std::size_t size = read_u32(bytes, position + 4, big_endian);
        if (size > bytes.size() - start) {
            return {bytes};
        }
        if (tag_equals(bytes, position, "DATA") && size > 0) {
            slices.push_back(bytes.subspan(slice_start, start - slice_start));
            slice_start = start + size;
        }
        position = start + size;
    }
    if (position != bytes.size()) {
        return {bytes};
    }
    if (slice_start < bytes.size()) {
        slices.push_back(bytes.subspan(slice_start));
    }
    return slices.empty() ? std::vector<std::span<const std::uint8_t>>{bytes} : slices;
}

class IdBytes {
public:
    explicit IdBytes(std::span<const std::int64_t> ids) {
        for (const auto id : ids) {
            const auto value = static_cast<std::uint32_t>(id);
            add(value, id);
            add(byte_swapped(value), id);
        }
    }

    std::vector<std::int64_t> matched_ids_in(std::span<const std::span<const std::uint8_t>> slices) const {
        std::vector<std::int64_t> matched;
        std::unordered_set<std::int64_t> seen;
        for (const auto bytes : slices) {
            for (std::size_t i = 0; i + 4 <= bytes.size(); ++i) {
                const auto value = static_cast<std::uint32_t>(bytes[i]) |
                                   (static_cast<std::uint32_t>(bytes[i + 1]) << 8) |
                                   (static_cast<std::uint32_t>(bytes[i + 2]) << 16) |
                                   (static_cast<std::uint32_t>(bytes[i + 3]) << 24);
                if (!low_[value & 0xFFFFu]) {
                    continue;
                }
                const auto [first, last] = values_.equal_range(value);
                for (auto it = first; it != last; ++it) {
                    if (seen.insert(it->second).second) {
                        matched.push_back(it->second);
                    }
                }
            }
        }
        return matched;
    }

    std::vector<std::int64_t> matched_ids_in(std::span<const std::uint8_t> bytes) const {
        const std::array<std::span<const std::uint8_t>, 1> single{bytes};
        return matched_ids_in(single);
    }

private:
    void add(std::uint32_t value, std::int64_t id) {
        values_.emplace(value, id);
        low_.set(value & 0xFFFFu);
    }

    std::unordered_multimap<std::uint32_t, std::int64_t> values_;
    std::bitset<0x10000> low_;
};

bool is_file(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::is_regular_file(file, error);
}

void collect_dir_banks(const std::filesystem::path& folder, std::unordered_set<std::string>& seen,
                       std::vector<std::filesystem::path>& out) {
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied,
                                                error),
         end;
         !error && it != end; it.increment(error)) {
        std::error_code entry_error;
        if (it->is_symlink(entry_error) || !it->is_regular_file(entry_error)) {
            continue;
        }
        if (file_kind(it->path()) == FileKind::Bank && seen.insert(file_key(it->path())).second) {
            out.push_back(it->path());
        }
    }
}

void collect_immediate_subdir_banks(const std::filesystem::path& folder, std::unordered_set<std::string>& seen,
                                    std::vector<std::filesystem::path>& out) {
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied,
                                                error),
         end;
         !error && it != end; it.increment(error)) {
        std::error_code entry_error;
        if (it->is_symlink(entry_error) || !it->is_directory(entry_error)) {
            continue;
        }
        collect_dir_banks(it->path(), seen, out);
    }
}

void collect_recursive_banks(const std::filesystem::path& folder, std::unordered_set<std::string>& seen,
                             std::vector<std::filesystem::path>& out) {
    std::error_code error;
    for (std::filesystem::recursive_directory_iterator it(
             folder, std::filesystem::directory_options::skip_permission_denied, error),
         end;
         !error && it != end; it.increment(error)) {
        std::error_code entry_error;
        if (it->is_symlink(entry_error)) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(entry_error) && file_kind(it->path()) == FileKind::Bank &&
            seen.insert(file_key(it->path())).second) {
            out.push_back(it->path());
        }
    }
}

bool is_inside_or_equal(const std::filesystem::path& path, const std::filesystem::path& base) {
    const auto rel = path.lexically_relative(base);
    return !rel.empty() && *rel.begin() != "..";
}

bool looks_like_audio_dir(const std::filesystem::path& folder) {
    if (soundbanks_info(folder)) {
        return true;
    }
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, std::filesystem::directory_options::skip_permission_denied,
                                                error),
         end;
         !error && it != end; it.increment(error)) {
        std::error_code entry_error;
        if (!it->is_regular_file(entry_error)) {
            continue;
        }
        const auto kind = file_kind(it->path());
        if (kind == FileKind::Bank || kind == FileKind::Package) {
            return true;
        }
    }
    return false;
}

std::vector<std::filesystem::path> unopened_loose_banks(const Workspace& workspace) {
    auto seen = workspace.open_files();
    std::vector<std::filesystem::path> banks;
    std::unordered_set<std::string> visited_dirs;
    std::unordered_set<std::string> visited_subdirs;
    std::unordered_set<std::string> visited_trees;

    const auto scan_input = [&](const InputFile& input) {
        if (!is_file(input.file)) {
            return;
        }
        const auto folder = input.file.parent_path();
        if (!folder.empty()) {
            if (visited_dirs.insert(file_key(folder)).second) {
                collect_dir_banks(folder, seen, banks);
            }
            if (visited_subdirs.insert(file_key(folder)).second) {
                collect_immediate_subdir_banks(folder, seen, banks);
            }
        }
        const auto parent = folder.parent_path();
        if (!parent.empty() && parent != folder) {
            if (visited_dirs.insert(file_key(parent)).second) {
                collect_dir_banks(parent, seen, banks);
            }
            const bool in_base = input.in_folder && !input.base.empty() && is_inside_or_equal(parent, input.base);
            if ((in_base || looks_like_audio_dir(parent)) && visited_subdirs.insert(file_key(parent)).second) {
                collect_immediate_subdir_banks(parent, seen, banks);
            }
        }
        if (input.in_folder && !input.base.empty() && visited_trees.insert(file_key(input.base)).second) {
            collect_recursive_banks(input.base, seen, banks);
        }
    };

    for (const auto& bank : workspace.banks()) {
        if (!bank.in_package) {
            scan_input(bank.input);
        }
    }
    for (const auto& package : workspace.packages()) {
        scan_input(package.input);
    }
    return banks;
}

void record_lang(std::unordered_map<std::int64_t, std::vector<std::uint32_t>>& users, std::int64_t id,
                 std::uint32_t lang) {
    auto& langs = users[id];
    if (std::ranges::find(langs, lang) == langs.end()) {
        langs.push_back(lang);
    }
}

void collect_bank_candidate_refs(const wwiser::Root& root, const std::unordered_set<std::int64_t>& candidate_set,
                                 std::uint32_t lang, std::vector<std::pair<std::int64_t, std::uint32_t>>& out) {
    for (const auto* object : wwiser::hirc_items(root)) {
        for (const auto id : referenced_media(*object)) {
            if (candidate_set.contains(id)) {
                out.emplace_back(id, lang);
            }
        }
    }
}

// Maps each candidate media ID referenced by an unopened packed bank or
// unopened loose .bnk file to the bank languages that reference it.
std::unordered_map<std::int64_t, std::vector<std::uint32_t>> external_media_users(
    const Workspace& workspace, std::span<const std::int64_t> candidates) {
    std::unordered_map<std::int64_t, std::vector<std::uint32_t>> users;
    if (candidates.empty()) {
        return users;
    }
    const IdBytes id_bytes(candidates);
    const std::unordered_set<std::int64_t> candidate_set(candidates.begin(), candidates.end());
    const auto& options = workspace.bank_options();

    // Unopened packed banks in open packages.
    for (std::size_t p = 0; p < workspace.packages().size(); ++p) {
        const auto& package = *workspace.packages()[p].package;
        for (const auto& entry : package.entries(wwiser::PackageTable::Banks)) {
            if (workspace.packed_bank(p, entry)) {
                continue;  // already open: never read stale pre-edit bytes from the .pck
            }
            auto bytes = package.bytes(entry);
            const auto matched = id_bytes.matched_ids_in(non_data_slices(bytes));
            if (matched.empty()) {
                continue;
            }
            const auto entry_lang = workspace.copy_language({{FileKind::Package, p}, 0, entry.language_id});
            try {
                auto root = wwiser::parse_bank(std::move(bytes), std::to_string(entry.id), {}, options);
                std::uint32_t lang = root_language(*root);
                if (entry_lang != 0 && (root->version() <= 122 || root->lang() == 0)) {
                    lang = entry_lang;
                }
                std::vector<std::pair<std::int64_t, std::uint32_t>> hits;
                collect_bank_candidate_refs(*root, candidate_set, lang, hits);
                for (const auto& [id, ref_lang] : hits) {
                    record_lang(users, id, ref_lang);
                }
            } catch (const std::exception&) {
                for (const auto id : matched) {
                    record_lang(users, id, entry_lang);
                }
            }
        }
    }

    // Unopened loose .bnk files on disk.
    const auto loose = unopened_loose_banks(workspace);
    std::vector<std::vector<std::pair<std::int64_t, std::uint32_t>>> hits_per_file(loose.size());
    parallel_for(loose.size(), [&](std::size_t i) {
        const auto& file = loose[i];
        std::vector<std::uint8_t> bytes;
        try {
            bytes = wwiser::read_bank_without_media(file, options);
        } catch (const std::exception&) {
            return;
        }
        const auto matched = id_bytes.matched_ids_in(bytes);
        if (matched.empty()) {
            return;
        }
        try {
            auto root = wwiser::parse_bank_file(file, options);
            collect_bank_candidate_refs(*root, candidate_set, root_language(*root), hits_per_file[i]);
        } catch (const std::exception&) {
            for (const auto id : matched) {
                hits_per_file[i].emplace_back(id, 0u);
            }
        }
    });
    for (const auto& hits : hits_per_file) {
        for (const auto& [id, lang] : hits) {
            record_lang(users, id, lang);
        }
    }
    return users;
}

}  // namespace

void Workspace::record_reference_changes(const wwiser::Root& before, const wwiser::Root& after, Change& change) {
    if (change.structure == StructureEdit::UnusedMediaRemoved) {
        return;
    }
    change.removed_objects.clear();
    change.detached_media.clear();
    change.removed_media.clear();
    change.added_references.clear();
    const auto old = bank_references(before);
    const auto now = bank_references(after);
    difference(old.objects, now.objects, change.removed_objects);
    difference(old.media, now.media, change.detached_media);
    difference(now.references, old.references, change.added_references);
}

void Workspace::record_field_reference_changes(const wwiser::FieldRef& field, const wwiser::FieldValue& original,
                                               Change& change) {
    change.detached_media.clear();
    change.removed_media.clear();
    change.added_references.clear();
    if (change.block || field.part_index()) {
        return;
    }
    const auto& node = field.field();
    const auto previous = wwiser::as_int(original);
    const auto current = wwiser::as_int(change.value);
    if (!current || previous == current) {
        return;
    }
    if (is_media_reference_field(node)) {
        if (previous && valid_media_id(*previous)) {
            change.detached_media.push_back(*previous);
        }
    } else if (media_entry_of(node) && node.name() == "id") {
        if (previous && valid_media_id(*previous)) {
            change.removed_media.push_back(*previous);
        }
    }
    if (const auto* owner = field_owner(node)) {
        if (const auto owner_id = wwiser::Hierarchy::id(*owner); owner_id && object_reference(*owner, node)) {
            change.added_references.push_back({*owner_id, *current, std::string(node.name())});
        }
    }
}

bool Workspace::media_in_use(FileRef file, std::int64_t id, std::uint32_t language) const {
    const auto copy_lang = file.kind == FileKind::Bank ? bank_language(file.index) : copy_language({file, id, language});
    if (has_open_media_owner(*this, id, copy_lang)) {
        return true;
    }
    const auto external = external_media_users(*this, std::span(&id, 1));
    const auto it = external.find(id);
    return it != external.end() && languages_include_compatible(it->second, copy_lang);
}

void Workspace::check_references(std::vector<Issue>& issues, bool check_external) const {
    struct DetachedEntry {
        std::size_t index = 0;
        FileRef file;
        std::uint32_t bank_lang = 0;
    };
    struct PendingUnused {
        std::int64_t id = 0;
        std::size_t change_index = 0;
        MediaLocation copy;
        std::uint32_t copy_lang = 0;
    };

    std::map<std::int64_t, std::size_t> removed;
    std::map<std::pair<std::int64_t, std::uint32_t>, std::size_t> removed_media;
    std::map<std::int64_t, std::vector<DetachedEntry>> detached;
    std::set<std::tuple<std::size_t, std::int64_t, std::string, std::int64_t>> reported;
    std::set<std::tuple<std::size_t, std::int64_t, std::int64_t>> reported_media;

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
        const auto bank_lang = change.file.kind == FileKind::Bank ? bank_language(change.file.index) : 0u;
        for (const auto id : change.removed_objects) {
            if (!hierarchy().object(id)) {
                removed[id] = i;
            }
        }
        for (const auto id : change.detached_media) {
            detached[id].push_back({i, change.file, bank_lang});
        }
        if (change.kind == ChangeKind::Structure && change.structure == StructureEdit::UnusedMediaRemoved) {
            const auto removed_lang =
                change.file.kind == FileKind::Package ? copy_language(change.location) : bank_lang;
            removed_media[{change.media, removed_lang}] = i;
        }
        for (const auto id : change.removed_media) {
            removed_media[{id, bank_lang}] = i;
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
    for (const auto& [key, index] : removed_media) {
        const auto [id, removed_lang] = key;
        const auto copies = locate_media(id);
        for (const auto* owner : media_owners(id)) {
            const auto owner_lang = bank_language(owner->root());
            if (!languages_compatible(owner_lang, removed_lang)) {
                continue;
            }
            const bool covered = std::ranges::any_of(copies, [&](const MediaLocation& copy) {
                const auto lang = copy_language(copy);
                return removed_lang != 0 ? (lang == 0 || lang == removed_lang)
                                         : languages_compatible(owner_lang, lang);
            });
            if (covered) {
                continue;
            }
            const auto bank = bank_index(owner->root()).value();
            const auto owner_id = wwiser::Hierarchy::id(*owner).value_or(0);
            if (reported_media.emplace(bank, owner_id, id).second) {
                const auto title = std::format("{} {} ({})", object_kind(*owner), owner_id,
                                               file_name({FileKind::Bank, bank}));
                issues.push_back(
                    {.kind = IssueKind::RemovedMediaReferenced, .change = index, .media = id, .owner = title});
            }
        }
    }

    std::vector<PendingUnused> pending;
    std::vector<std::int64_t> candidate_ids;
    std::unordered_set<std::int64_t> seen_candidates;
    for (const auto& [id, entries] : detached) {
        for (const auto& copy : locate_media(id)) {
            const auto copy_lang = copy_language(copy);
            if (has_open_media_owner(*this, id, copy_lang)) {
                continue;
            }
            std::optional<std::size_t> matched_index;
            for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
                if (languages_compatible(it->bank_lang, copy_lang) &&
                    (copy.file == it->file || in_voice_language(copy))) {
                    matched_index = it->index;
                    break;
                }
            }
            if (!matched_index) {
                continue;
            }
            pending.push_back({id, *matched_index, copy, copy_lang});
            if (seen_candidates.insert(id).second) {
                candidate_ids.push_back(id);
            }
        }
    }
    if (!candidate_ids.empty()) {
        const auto external = check_external ? external_media_users(*this, candidate_ids)
                                             : std::unordered_map<std::int64_t, std::vector<std::uint32_t>>{};
        for (const auto& item : pending) {
            if (const auto it = external.find(item.id);
                it != external.end() && languages_include_compatible(it->second, item.copy_lang)) {
                continue;
            }
            issues.push_back({.kind = IssueKind::UnusedMedia,
                              .change = item.change_index,
                              .media = item.id,
                              .owner = location_name(item.copy),
                              .unused_media = item.copy});
        }
    }
}

}  // namespace wq
