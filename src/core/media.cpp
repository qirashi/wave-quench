#include "core/media.h"

#include <wwiser/finder.h>

namespace wq {
namespace {

constexpr std::int64_t kInvalidMediaId = 0xffffffff;

bool valid_media_id(std::int64_t id) noexcept {
    return id > 0 && id != kInvalidMediaId;
}

void add_media_id(std::vector<std::int64_t>& ids, std::unordered_set<std::int64_t>& seen,
                  const wwiser::Object& object, std::string_view field_name) {
    if (const auto* field = wwiser::direct_field(object, field_name)) {
        const auto id = field->int_value();
        if (valid_media_id(id) && seen.insert(id).second) {
            ids.push_back(id);
        }
    }
}

void add_source_media(const wwiser::Object& source, std::vector<std::int64_t>& ids,
                      std::unordered_set<std::int64_t>& seen) {
    if (const auto* info = wwiser::find_object(source, "AkMediaInformation")) {
        add_media_id(ids, seen, *info, "sourceID");
        add_media_id(ids, seen, *info, "uFileID");
    }
}

void add_fx_media(const wwiser::Object& fx_base, std::vector<std::int64_t>& ids,
                  std::unordered_set<std::int64_t>& seen) {
    for (const auto* child : fx_base.children()) {
        if (child->kind() != wwiser::NodeKind::List || child->name() != "media") {
            continue;
        }
        for (const auto* item : child->children()) {
            if (item->kind() == wwiser::NodeKind::Object && item->name() == "AkMediaMap") {
                add_media_id(ids, seen, static_cast<const wwiser::Object&>(*item), "sourceId");
            }
        }
    }
}

// Ids of the bank's sources kept that way, each once, in the bank's order.
template <typename Kept>
std::vector<std::int64_t> source_ids(const wwiser::Root& bank, Kept kept) {
    std::vector<std::int64_t> ids;
    std::unordered_set<std::int64_t> seen;
    for (const auto* item : wwiser::hirc_items(bank)) {
        for (const auto& ref : wwiser::Hierarchy::sources(*item)) {
            if (kept(ref.storage) && seen.insert(ref.source_id).second) {
                ids.push_back(ref.source_id);
            }
        }
    }
    return ids;
}

constexpr std::int64_t kCodecType = 1;

constexpr std::int64_t plugin_of(std::int64_t codec) noexcept {
    return (codec << 16) | kCodecType;
}

}  // namespace

std::optional<std::int64_t> codec_plugin(std::uint16_t format_tag) noexcept {
    switch (format_tag) {
        case 0x0001:
        case 0xFFFE: return plugin_of(1);  // PCM
        case 0x0002:
        case 0x8311: return plugin_of(2);     // ADPCM
        case 0xFFFF: return plugin_of(4);     // Vorbis
        case 0x3040: return plugin_of(0x13);  // Opus
        case 0x3041: return plugin_of(0x14);  // WEM Opus
        default: return std::nullopt;
    }
}

std::unordered_set<std::int64_t> prefetched_media(const wwiser::Root& bank) {
    const auto ids = source_ids(bank, [](wwiser::MediaStorage storage) { return storage == wwiser::MediaStorage::Prefetch; });
    return {ids.begin(), ids.end()};
}

std::vector<std::int64_t> streamed_media(const wwiser::Root& bank) {
    return source_ids(bank, [](wwiser::MediaStorage storage) { return storage != wwiser::MediaStorage::Bank; });
}

std::vector<std::int64_t> referenced_media(const wwiser::Object& object) {
    std::vector<std::int64_t> ids;
    std::unordered_set<std::int64_t> seen;
    for (const auto* child : object.children()) {
        if (child->kind() != wwiser::NodeKind::Object || !child->name().ends_with("InitialValues")) {
            continue;
        }
        const auto& values = static_cast<const wwiser::Object&>(*child);
        if (values.name() == "FxBaseInitialValues") {
            add_fx_media(values, ids, seen);
        } else if (values.name() == "AudioDeviceInitialValues") {
            if (const auto* fx_base = wwiser::find_object(values, "FxBaseInitialValues")) {
                add_fx_media(*fx_base, ids, seen);
            }
        }
        for (const auto* entry : values.children()) {
            if (entry->kind() == wwiser::NodeKind::Object && entry->name() == "AkBankSourceData") {
                add_source_media(static_cast<const wwiser::Object&>(*entry), ids, seen);
            } else if (entry->kind() == wwiser::NodeKind::List && entry->name() == "pSource") {
                for (const auto* item : entry->children()) {
                    if (item->kind() == wwiser::NodeKind::Object && item->name() == "AkBankSourceData") {
                        add_source_media(static_cast<const wwiser::Object&>(*item), ids, seen);
                    }
                }
            } else if (entry->kind() == wwiser::NodeKind::List && entry->name() == "pPlaylist") {
                for (const auto* item : entry->children()) {
                    if (item->kind() == wwiser::NodeKind::Object && item->name() == "AkTrackSrcInfo") {
                        add_media_id(ids, seen, static_cast<const wwiser::Object&>(*item), "sourceID");
                    }
                }
            }
        }
    }
    return ids;
}

bool is_media_reference_field(const wwiser::Field& field) {
    const auto* parent = field.parent();
    if (!parent || parent->kind() != wwiser::NodeKind::Object) {
        return false;
    }
    const auto parent_name = parent->name();
    const auto field_name = field.name();
    return (parent_name == "AkMediaInformation" && (field_name == "sourceID" || field_name == "uFileID")) ||
           (parent_name == "AkMediaMap" && field_name == "sourceId") ||
           (parent_name == "AkTrackSrcInfo" && field_name == "sourceID");
}

}  // namespace wq
