// Workspace: finding, reading and replacing the copies of a .wem.

#include "core/workspace.h"

#include "core/files.h"
#include "core/media.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/music_length.h>
#include <wwiser/wem.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace wq {
namespace {

using wwiser::LogLevel;

bool same_copy(const MediaLocation& a, const MediaLocation& b) {
    return a.file == b.file && a.id == b.id && a.language == b.language;
}

bool location_less(const MediaLocation& a, const MediaLocation& b) {
    return std::tuple(a.file.kind, a.file.index, a.language) < std::tuple(b.file.kind, b.file.index, b.language);
}

std::optional<wwiser::BankMedia> find_entry(const wwiser::Root& bank, std::int64_t id) {
    for (const auto& entry : wwiser::bank_media(bank)) {
        if (entry.id == id) {
            return entry;
        }
    }
    return std::nullopt;
}

}  // namespace


std::vector<MediaLocation> Workspace::file_media(FileRef file) const {
    std::vector<MediaLocation> locations;
    switch (file.kind) {
        case FileKind::Bank: {
            const auto& root = *banks_.at(file.index).root;
            const auto prefetched = prefetched_media(root);
            for (const auto& entry : wwiser::bank_media(root)) {
                locations.push_back({file, entry.id, 0, entry.size, prefetched.contains(entry.id)});
            }
            break;
        }
        case FileKind::Package:
            for (const auto& entry : packages_.at(file.index).package->entries(wwiser::PackageTable::Sounds)) {
                locations.push_back({file, static_cast<std::int64_t>(entry.id), entry.language_id,
                                     static_cast<std::size_t>(entry.size), false});
            }
            break;
        case FileKind::Media: {
            const auto& media = media_.at(file.index);
            const auto size = media.replacement ? media.replacement->size() : media.size;
            locations.push_back({file, media.id, 0, static_cast<std::size_t>(size), false});
            break;
        }
    }
    return locations;
}

std::vector<MediaLocation> Workspace::locate_media(std::int64_t id) const {
    std::vector<MediaLocation> locations;
    const auto [first, last] = media_index_.equal_range(id);
    for (auto it = first; it != last; ++it) {
        locations.push_back(it->second);
    }
    std::ranges::sort(locations, location_less);
    return locations;
}

std::optional<MediaLocation> Workspace::preferred_copy(std::int64_t id) const {
    const auto copies = locate_media(id);
    const auto first = [this, &copies](bool whole, bool voiced) -> std::optional<MediaLocation> {
        const auto it = std::ranges::find_if(copies, [&](const MediaLocation& copy) {
            return (!whole || !copy.prefetch) && (!voiced || in_voice_language(copy));
        });
        return it != copies.end() ? std::optional(*it) : std::nullopt;
    };
    for (const auto& [whole, voiced] : {std::pair(true, true), {true, false}, {false, true}, {false, false}}) {
        if (auto copy = first(whole, voiced)) {
            return copy;
        }
    }
    return std::nullopt;
}

std::vector<const wwiser::Object*> Workspace::media_owners(std::int64_t id) const {
    std::vector<const wwiser::Object*> owners;
    const auto [first, last] = media_owners_.equal_range(id);
    for (auto it = first; it != last; ++it) {
        if (std::ranges::find(owners, it->second) == owners.end()) {
            owners.push_back(it->second);
        }
    }
    return owners;
}

std::vector<std::uint8_t> Workspace::media_bytes(const MediaLocation& location) const {
    switch (location.file.kind) {
        case FileKind::Bank: {
            const auto& root = *banks_.at(location.file.index).root;
            const auto entry = find_entry(root, location.id);
            if (!entry) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            return wwiser::media_bytes(root, *entry);
        }
        case FileKind::Package: {
            const auto& package = *packages_.at(location.file.index).package;
            const auto* entry = package.find(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(location.id),
                                             location.language);
            if (!entry) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            return package.bytes(*entry);
        }
        case FileKind::Media: break;
    }
    const auto& media = media_.at(location.file.index);
    return media.replacement ? *media.replacement : read_bytes(media.input.file);
}

std::string Workspace::language_name(FileRef package, std::uint32_t language) const {
    if (package.kind != FileKind::Package) {
        return {};
    }
    const auto& languages = packages_.at(package.index).package->languages();
    const auto it = languages.find(language);
    return it != languages.end() ? it->second : std::to_string(language);
}

std::string Workspace::location_name(const MediaLocation& location) const {
    std::string name = file_name(location.file);
    const auto language = voice_language_name(copy_language(location));
    if (!language.empty()) {
        name += " · " + language;
    }
    return name;
}

// ---------------------------------------------------------------- editing

// Media changes of a bank or package entry cannot coalesce across a later
// ChangeKind::Structure barrier whose captured bytes already hold the earlier data.
std::optional<std::size_t> Workspace::live_media_change(const MediaLocation& location) const {
    for (std::size_t i = changes_.size(); i-- > 0;) {
        const Change& change = changes_[i];
        if (location.file.kind == FileKind::Bank && change.file == location.file &&
            change.kind == ChangeKind::Structure) {
            return std::nullopt;
        }
        if (location.file.kind == FileKind::Package && change.file == location.file &&
            change.kind == ChangeKind::Structure && change.location.id == location.id &&
            change.location.language == location.language) {
            return std::nullopt;
        }
        if (change.kind == ChangeKind::Media && same_copy(change.location, location)) {
            return i;
        }
    }
    return std::nullopt;
}

std::vector<std::uint8_t> Workspace::stored_part(const MediaLocation& location,
                                                 std::span<const std::uint8_t> data) const {
    if (!location.prefetch) {
        return {data.begin(), data.end()};
    }
    // The bank keeps as much of the new file as it kept of the old one, and
    // at least its whole header.
    std::size_t size = location.size;
    if (const auto existing = live_media_change(location)) {
        size = changes_[*existing].original.size();
    }
    if (const auto info = wwiser::read_wem_info(data)) {
        size = std::max(size, info->data_offset);
    }
    size = std::min(size, data.size());
    return {data.begin(), data.begin() + static_cast<std::ptrdiff_t>(size)};
}

void Workspace::apply_media(const MediaLocation& location, std::span<const std::uint8_t> data) {
    switch (location.file.kind) {
        case FileKind::Bank:
            if (!wwiser::replace_media(*banks_.at(location.file.index).root, location.id, data)) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            return;
        case FileKind::Package:
            if (!packages_.at(location.file.index)
                     .package->replace(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(location.id),
                                       {data.begin(), data.end()}, location.language)) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            return;
        case FileKind::Media:
            media_.at(location.file.index).replacement = std::vector<std::uint8_t>(data.begin(), data.end());
            return;
    }
}

void Workspace::record_media(const MediaLocation& location, SharedBytes original, SharedBytes stored,
                             SharedBytes replacement, const std::filesystem::path& source,
                             const std::string& archive_source) {
    const bool unchanged = std::ranges::equal(stored.get(), original.get());
    const auto existing = live_media_change(location);
    if (existing) {
        if (unchanged) {
            erase_change(*existing, changes_[*existing]);
        } else {
            Change updated = changes_[*existing];
            updated.replacement = std::move(replacement);
            updated.stored = std::move(stored);
            updated.source = source;
            updated.archive_source = archive_source;
            update_change(*existing, std::move(updated));
        }
        return;
    }
    if (unchanged) {
        return;
    }
    Change change;
    change.kind = ChangeKind::Media;
    change.file = location.file;
    change.location = location;
    change.source = source;
    change.archive_source = archive_source;
    change.original = std::move(original);
    change.replacement = std::move(replacement);
    change.stored = std::move(stored);
    insert_change(changes_.size(), std::move(change));
}

void Workspace::replace_copy(const MediaLocation& location, const SharedBytes& data,
                             const std::filesystem::path& source, const std::string& archive_source) {
    const auto existing = live_media_change(location);
    SharedBytes original = existing ? changes_[*existing].original : SharedBytes(media_bytes(location));
    const SharedBytes stored = location.prefetch ? SharedBytes(stored_part(location, data)) : data;
    apply_media(location, stored);
    record_media(location, std::move(original), stored, data, source, archive_source);
    unsaved_ = true;
    log(LogLevel::Info, std::format("{}.wem replaced in {}", location.id, location_name(location)));
}

std::size_t Workspace::replace_copies(MediaReplacement replacement) {
    const auto copies =
        replacement.copies ? std::move(*replacement.copies) : copies_to_replace(replacement.id, replacement.scope);
    const SharedBytes data(std::move(replacement.data));  // one buffer for every copy
    for (const auto& location : copies) {
        replace_copy(location, data, replacement.source, replacement.archive_source);
    }
    if (!copies.empty()) {
        fit_music_length(replacement.id, data, copies);
        fit_codec(replacement.id, data, copies);
        fit_in_memory_size(replacement.id, data, copies);
    }
    return copies.size();
}

std::vector<std::size_t> Workspace::replace_media(std::vector<MediaReplacement> replacements) {
    std::vector<std::size_t> counts;
    counts.reserve(replacements.size());
    const EditStep step(history_);
    try {
        for (auto& replacement : replacements) {
            counts.push_back(replace_copies(std::move(replacement)));
        }
    } catch (...) {
        request_reindex();  // the copies replaced so far stay, with their changes
        throw;
    }
    request_reindex();
    return counts;
}

std::size_t Workspace::replace_media(std::int64_t id, std::vector<std::uint8_t> data,
                                     const std::filesystem::path& source, const ReplaceScope& scope) {
    std::vector<MediaReplacement> replacements;
    replacements.push_back({id, std::move(data), source, scope});
    return replace_media(std::move(replacements)).front();
}

void Workspace::fit_music_length(std::int64_t id, std::span<const std::uint8_t> wem,
                                 std::span<const MediaLocation> replaced) {
    const auto info = wwiser::read_wem_info(wem);
    if (!info || !info->samples || info->sample_rate == 0) {
        return;
    }
    std::unordered_set<const wwiser::Root*> affected_set;
    for (const auto* owner : media_owners(id)) {
        if (owner->name() != "CAkMusicTrack") {
            continue;
        }
        for (const auto& source : wwiser::Hierarchy::sources(*owner)) {
            if (source.source_id == id && source_uses_replaced(source, replaced)) {
                affected_set.insert(&owner->root());
                break;
            }
        }
    }
    if (affected_set.empty()) {
        return;
    }
    std::vector<const wwiser::Root*> affected_banks;
    affected_banks.reserve(affected_set.size());
    for (const auto* bank : roots()) {
        if (affected_set.contains(bank)) {
            affected_banks.push_back(bank);
        }
    }
    const double duration_ms = static_cast<double>(*info->samples) * 1000.0 / info->sample_rate;
    const auto edits = wwiser::music_length_edits(affected_banks, id, duration_ms);
    for (const auto& edit : edits) {
        record_field(*edit.field, edit.value, id);
    }
    if (!edits.empty()) {
        log(LogLevel::Info, std::format("{}.wem: music length {:.3f} ms ({} fields)", id, duration_ms, edits.size()));
    }
}

// The game decodes a .wem by the codec of its source, not by its header.
void Workspace::fit_codec(std::int64_t id, std::span<const std::uint8_t> wem, std::span<const MediaLocation> replaced) {
    const auto info = wwiser::read_wem_info(wem);
    const auto plugin = info ? codec_plugin(info->format_tag) : std::nullopt;
    if (!plugin) {
        return;
    }
    std::size_t count = 0;
    for (const auto* owner : media_owners(id)) {
        for (const auto& source : wwiser::Hierarchy::sources(*owner)) {
            if (source.source_id != id || source.plugin_id == *plugin || !source_uses_replaced(source, replaced)) {
                continue;
            }
            if (const wwiser::Field* field = wwiser::direct_field(*source.source, "ulPluginID")) {
                record_field(*field, *plugin, id);
                ++count;
            }
        }
    }
    if (count != 0) {
        log(LogLevel::Info, std::format("{}.wem: codec {} in {} sources", id, info->codec(), count));
    }
}

// The whole copies a source outside them plays: those in the language of its
// bank if one is in it, else all of them. A prefetched start isn't one.
std::vector<MediaLocation> Workspace::played_copies(const wwiser::MediaRef& source) const {
    std::vector<MediaLocation> whole;
    std::ranges::copy_if(locate_media(source.source_id), std::back_inserter(whole),
                         [](const MediaLocation& copy) { return !copy.prefetch; });
    const auto language = bank_language(source.source->root());
    const auto in_language = [&](const MediaLocation& copy) { return copy_language(copy) == language; };
    if (std::ranges::any_of(whole, in_language)) {
        std::erase_if(whole, [&](const MediaLocation& copy) { return !in_language(copy); });
    }
    return whole;
}

bool Workspace::source_uses_replaced(const wwiser::MediaRef& source, std::span<const MediaLocation> replaced) const {
    const auto is_replaced = [&](const MediaLocation& copy) {
        return std::ranges::any_of(replaced, [&](const MediaLocation& other) { return same_copy(other, copy); });
    };
    const auto own_bank_replaced = [&] {
        const auto index = bank_index(source.source->root());
        if (!index) {
            return false;
        }
        const FileRef bank{FileKind::Bank, *index};
        return std::ranges::any_of(replaced, [&](const MediaLocation& copy) {
            return copy.file == bank && copy.id == source.source_id;
        });
    };
    const auto streamed_locations = [&] {
        std::vector<MediaLocation> streamed;
        std::ranges::copy_if(locate_media(source.source_id), std::back_inserter(streamed),
                             [](const MediaLocation& copy) { return copy.file.kind != FileKind::Bank; });
        const auto language = bank_language(source.source->root());
        const auto in_language = [&](const MediaLocation& copy) { return copy_language(copy) == language; };
        if (std::ranges::any_of(streamed, in_language)) {
            std::erase_if(streamed, [&](const MediaLocation& copy) { return !in_language(copy); });
        }
        return streamed;
    };
    const bool has_own_entry = find_entry(source.source->root(), source.source_id).has_value();
    switch (source.storage) {
        case wwiser::MediaStorage::Bank:
            return has_own_entry ? own_bank_replaced() : std::ranges::any_of(played_copies(source), is_replaced);
        case wwiser::MediaStorage::Prefetch:
            return (has_own_entry && own_bank_replaced()) || std::ranges::any_of(streamed_locations(), is_replaced);
        case wwiser::MediaStorage::Streamed:
            return std::ranges::any_of(streamed_locations(), is_replaced);
    }
    return false;
}

// An in-memory source whose bank doesn't keep its .wem plays it from another
// bank or a file the game loads itself (Unreal's event packages); it keeps
// the size of the whole file. Its own bank's sources replace_media sets.
void Workspace::fit_in_memory_size(std::int64_t id, std::span<const std::uint8_t> wem,
                                   std::span<const MediaLocation> replaced) {
    const auto size = static_cast<std::int64_t>(wem.size());
    const auto is_replaced = [&](const MediaLocation& copy) {
        return std::ranges::any_of(replaced, [&](const MediaLocation& other) { return same_copy(other, copy); });
    };
    std::size_t count = 0;
    for (const auto* owner : media_owners(id)) {
        for (const auto& source : wwiser::Hierarchy::sources(*owner)) {
            if (source.source_id != id || source.storage != wwiser::MediaStorage::Bank ||
                find_entry(source.source->root(), id)) {
                continue;
            }
            const wwiser::Field* field = wwiser::find_field(*source.source, "uInMemoryMediaSize");
            if (field && field->int_value() != size && std::ranges::any_of(played_copies(source), is_replaced)) {
                record_field(*field, size, id);
                ++count;
            }
        }
    }
    if (count != 0) {
        log(LogLevel::Info, std::format("{}.wem: in-memory size {} in {} sources", id, size, count));
    }
}

}  // namespace wq
