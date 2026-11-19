#include "core/media.h"

namespace wq {
namespace {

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

}  // namespace wq
