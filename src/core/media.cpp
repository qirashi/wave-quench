#include "core/media.hpp"

#include "core/node_text.hpp"

#include <wwiser/finder.hpp>
#include <wwiser/value.hpp>

namespace wwtools {
namespace {

const wwiser::Node* direct_child(const wwiser::Node& node, wwiser::NodeKind kind, std::string_view name) {
    for (const auto& child : node.children()) {
        if (child->kind() == kind && child->name() == name) {
            return child.get();
        }
    }
    return nullptr;
}

std::optional<std::int64_t> int_field(const wwiser::Node& node, std::string_view name) {
    const auto* field = direct_field(node, name);
    return field ? wwiser::as_int(field->value()) : std::nullopt;
}

const wwiser::Field* payload_field(const wwiser::Root& bank) {
    const auto* chunk = direct_child(bank, wwiser::NodeKind::Object, "DataChunk");
    return chunk ? direct_field(*chunk, "pData") : nullptr;
}

}  // namespace

std::vector<BankMediaEntry> bank_media_entries(const wwiser::Root& bank) {
    std::vector<BankMediaEntry> entries;
    const auto* index = direct_child(bank, wwiser::NodeKind::Object, "MediaIndex");
    const auto* list = index ? direct_child(*index, wwiser::NodeKind::List, "pLoadedMedia") : nullptr;
    const std::size_t payload_size = bank_media_payload(bank).size();
    if (!list) {
        return entries;
    }
    for (const auto& child : list->children()) {
        const auto id = int_field(*child, "id");
        const auto offset = int_field(*child, "uOffset");
        const auto size = int_field(*child, "uSize");
        if (!id || !offset || !size || *offset < 0 || *size < 0) {
            continue;
        }
        const auto start = static_cast<std::size_t>(*offset);
        const auto length = static_cast<std::size_t>(*size);
        if (start <= payload_size && length <= payload_size - start) {
            entries.push_back({*id, start, length});
        }
    }
    return entries;
}

std::span<const std::uint8_t> bank_media_payload(const wwiser::Root& bank) {
    const auto* payload = payload_field(bank);
    return payload ? payload->bytes() : std::span<const std::uint8_t>{};
}

std::span<const std::uint8_t> bank_media_bytes(const wwiser::Root& bank, const BankMediaEntry& entry) {
    return bank_media_payload(bank).subspan(entry.offset, entry.size);
}

std::vector<const wwiser::Object*> hirc_items(const wwiser::Root& bank) {
    std::vector<const wwiser::Object*> items;
    const auto* chunk = direct_child(bank, wwiser::NodeKind::Object, "HircChunk");
    const auto* list = chunk ? direct_child(*chunk, wwiser::NodeKind::List, "listLoadedItem") : nullptr;
    if (!list) {
        return items;
    }
    for (const auto& child : list->children()) {
        if (child->kind() == wwiser::NodeKind::Object) {
            items.push_back(static_cast<const wwiser::Object*>(child.get()));
        }
    }
    return items;
}

namespace {

// Ids of the bank's sources kept that way, each once, in the bank's order.
template <typename Kept>
std::vector<std::int64_t> source_ids(const wwiser::Root& bank, Kept kept) {
    std::vector<std::int64_t> ids;
    std::unordered_set<std::int64_t> seen;
    for (const auto* item : hirc_items(bank)) {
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

}  // namespace wwtools
