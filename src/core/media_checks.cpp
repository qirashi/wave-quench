#include "core/media_checks.h"

#include "core/media.h"
#include "core/node_text.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>

#include <algorithm>
#include <span>
#include <string_view>
#include <vector>

namespace wq {
namespace {

constexpr std::size_t kHeaderBytes = 4096;  // fmt, cue, smpl and LIST come before data
constexpr std::int64_t kDefaultAlignment = 16;

bool is_inside(const wwiser::Node& node, const wwiser::Node& container) {
    for (const wwiser::Node* up = &node; up; up = up->parent()) {
        if (up == &container) {
            return true;
        }
    }
    return false;
}

std::int64_t int_of(const wwiser::Object& object, std::string_view name) {
    const auto* field = wwiser::direct_field(object, name);
    return field ? field->int_value() : 0;
}

std::int64_t alignment_of(const wwiser::Root& bank) {
    const auto alignment = wwiser::find_value(bank, "uAlignment");
    return alignment && alignment.int_value() > 0 ? alignment.int_value() : kDefaultAlignment;
}

// The start of a .wem kept in a bank, enough for its header.
std::vector<std::uint8_t> header_of(const wwiser::Root& bank, wwiser::BankMedia media) {
    media.size = std::min(media.size, kHeaderBytes);
    return wwiser::media_bytes(bank, media);
}

// The size of the whole file by its RIFF header.
std::optional<std::size_t> riff_size(std::span<const std::uint8_t> header, bool big_endian) {
    constexpr std::size_t kSizeAt = 4;
    if (header.size() < kSizeAt + 4) {
        return std::nullopt;
    }
    std::size_t size = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t byte = header[kSizeAt + (big_endian ? i : 3 - i)];
        size = (size << 8) | byte;
    }
    return size + 8;
}

struct StoredMedia {
    const wwiser::Root* bank = nullptr;
    wwiser::BankMedia media;
};

// The .wem of an in-bank source: in its own bank, else in another loaded one.
// Throws wwiser::Error if the DIDX of its bank points outside DATA.
std::optional<StoredMedia> stored_media(const wwiser::MediaRef& source, const wwiser::Hierarchy& loaded) {
    const auto& own = source.source->root();
    for (const auto& media : wwiser::bank_media(own)) {
        if (media.id == source.source_id) {
            return StoredMedia{&own, media};
        }
    }
    if (const auto data = loaded.find_media(source.source_id)) {
        return StoredMedia{data->bank, {source.source_id, data->offset, data->size}};
    }
    return std::nullopt;
}

// Whether a streamed .wem begins with the start its own bank keeps of it (a
// prefetched source). True if the bank keeps none: check_source tells.
bool starts_as_in_bank(const wwiser::MediaRef& source, const StreamedCopy& copy) {
    const auto& bank = source.source->root();
    std::vector<wwiser::BankMedia> media;
    try {
        media = wwiser::bank_media(bank);
    } catch (const wwiser::Error&) {
        return true;  // the DIDX of the bank is broken: check_media_entry tells
    }
    const auto entry = std::ranges::find(media, source.source_id, &wwiser::BankMedia::id);
    if (entry == media.end()) {
        return true;
    }
    const auto start = header_of(bank, *entry);
    return copy.bytes.size() >= start.size() && std::equal(start.begin(), start.end(), copy.bytes.begin());
}

}  // namespace

const wwiser::Object* media_entry_of(const wwiser::Field& field) {
    const auto* entry = field.parent();
    const auto* list = entry ? entry->parent() : nullptr;
    if (entry && entry->kind() == wwiser::NodeKind::Object && entry->name() == "MediaHeader" && list &&
        list->name() == "pLoadedMedia") {
        return static_cast<const wwiser::Object*>(entry);
    }
    return nullptr;
}

std::int64_t media_entry_id(const wwiser::Object& entry) {
    return int_of(entry, "id");
}

std::optional<wwiser::MediaRef> source_of(const wwiser::Field& field) {
    const auto* owner = field_owner(field);
    if (!owner) {
        return std::nullopt;
    }
    for (const auto& source : wwiser::Hierarchy::sources(*owner)) {
        if (is_inside(field, *source.source)) {
            return source;
        }
    }
    return std::nullopt;
}

std::optional<MediaProblem> check_media_entry(const wwiser::Root& bank, const wwiser::Object& entry, bool played) {
    const auto id = media_entry_id(entry);
    const auto offset = int_of(entry, "uOffset");
    const auto size = int_of(entry, "uSize");
    const MediaProblem broken{IssueKind::MediaEntryBroken, id, offset, size};
    const auto* payload = wwiser::find_field(bank, "pData");
    if (!payload || offset < 0 || size <= 0 || static_cast<std::size_t>(offset + size) > payload->byte_count() ||
        offset % alignment_of(bank) != 0) {
        return broken;
    }
    if (!played) {
        return std::nullopt;
    }
    const auto header = header_of(bank, {id, static_cast<std::size_t>(offset), static_cast<std::size_t>(size)});
    const auto wem = wwiser::read_wem_info(header);
    const auto whole = wem ? riff_size(header, wem->big_endian) : std::nullopt;
    const auto kept = static_cast<std::size_t>(size);
    if (!whole || (prefetched_media(bank).contains(id) ? *whole < kept : *whole != kept)) {
        return broken;
    }
    return std::nullopt;
}

namespace {

// A source whose .wem no loaded bank keeps, against the copies outside banks:
// an in-memory one keeps the size of the whole file, a prefetched one a start
// from its header to the whole file; both name its codec.
std::optional<MediaProblem> check_outside_banks(const wwiser::MediaRef& source, const wwiser::Field& kept,
                                                std::span<const StreamedCopy> copies) {
    const auto size = kept.int_value();
    for (const auto& copy : copies) {
        const auto wem = wwiser::read_wem_info(copy.bytes);
        if (!wem) {
            continue;  // not a .wem: the check of its replacement tells
        }
        const auto plugin = codec_plugin(wem->format_tag);
        if (plugin && *plugin != source.plugin_id) {
            return MediaProblem{IssueKind::SourceCodecMismatch, source.source_id, source.plugin_id, *plugin, wem};
        }
        const auto whole = static_cast<std::int64_t>(copy.size);
        if (source.storage == wwiser::MediaStorage::Bank && size != whole) {
            return MediaProblem{IssueKind::SourceSizeMismatch, source.source_id, size, whole, wem};
        }
        if (source.storage == wwiser::MediaStorage::Prefetch &&
            (size < static_cast<std::int64_t>(wem->data_offset) || size > whole)) {
            return MediaProblem{IssueKind::StreamedSizeOutside, source.source_id, size, whole, wem};
        }
    }
    return std::nullopt;
}

}  // namespace

std::optional<MediaProblem> check_source(const wwiser::MediaRef& source, const wwiser::Hierarchy& loaded,
                                         std::span<const StreamedCopy> outside) {
    if (source.storage == wwiser::MediaStorage::Streamed) {
        return std::nullopt;
    }
    const auto* kept = wwiser::find_field(*source.source, "uInMemoryMediaSize");
    if (!kept) {
        return std::nullopt;  // old banks: the .wem is at an offset of a file
    }
    std::optional<StoredMedia> stored;
    try {
        stored = stored_media(source, loaded);
    } catch (const wwiser::Error&) {
        return std::nullopt;  // the DIDX of the bank is broken: check_media_entry tells
    }
    if (!stored) {
        if (outside.empty()) {
            return MediaProblem{IssueKind::SourceMediaMissing, source.source_id};
        }
        return check_outside_banks(source, *kept, outside);
    }
    const auto size = static_cast<std::int64_t>(stored->media.size);
    if (kept->int_value() != size) {
        return MediaProblem{IssueKind::SourceSizeMismatch, source.source_id, kept->int_value(), size};
    }
    const auto wem = wwiser::read_wem_info(header_of(*stored->bank, stored->media));
    const auto plugin = wem ? codec_plugin(wem->format_tag) : std::nullopt;
    if (plugin && *plugin != source.plugin_id) {
        return MediaProblem{IssueKind::SourceCodecMismatch, source.source_id, source.plugin_id, *plugin, wem};
    }
    return std::nullopt;
}

std::optional<MediaProblem> check_streamed_source(const wwiser::MediaRef& source,
                                                  std::span<const StreamedCopy> copies) {
    if (source.storage == wwiser::MediaStorage::Bank) {
        return std::nullopt;
    }
    const auto* kept = wwiser::find_field(*source.source, "uInMemoryMediaSize");
    for (const auto& copy : copies) {
        const auto wem = wwiser::read_wem_info(copy.bytes);
        if (!wem) {
            continue;  // not a .wem: the check of its replacement tells
        }
        const auto plugin = codec_plugin(wem->format_tag);
        if (plugin && *plugin != source.plugin_id) {
            return MediaProblem{IssueKind::SourceCodecMismatch, source.source_id, source.plugin_id, *plugin, wem};
        }
        if (source.storage == wwiser::MediaStorage::Prefetch) {
            if (!starts_as_in_bank(source, copy)) {
                return MediaProblem{IssueKind::PrefetchStartMismatch, source.source_id};
            }
            continue;
        }
        const auto size = kept ? kept->int_value() : 0;
        if (kept &&
            (size < static_cast<std::int64_t>(wem->data_offset) || static_cast<std::uint64_t>(size) > copy.size)) {
            return MediaProblem{IssueKind::StreamedSizeOutside, source.source_id, size,
                                static_cast<std::int64_t>(copy.size), wem};
        }
    }
    return std::nullopt;
}

}  // namespace wq
