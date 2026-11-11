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

}  // namespace

std::unordered_set<std::int64_t> prefetched_media(const wwiser::Root& bank) {
    const auto ids = source_ids(bank, [](wwiser::MediaStorage storage) { return storage == wwiser::MediaStorage::Prefetch; });
    return {ids.begin(), ids.end()};
}

std::vector<std::int64_t> streamed_media(const wwiser::Root& bank) {
    return source_ids(bank, [](wwiser::MediaStorage storage) { return storage != wwiser::MediaStorage::Bank; });
}

}  // namespace wq
