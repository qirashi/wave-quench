#pragma once

#include <wwiser/hierarchy.hpp>
#include <wwiser/node.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_set>
#include <vector>

// The .wem stored in a bank, read from its DIDX and DATA without copying.

namespace wwtools {

struct BankMediaEntry {
    std::int64_t id = 0;
    std::size_t offset = 0;  // in the DATA payload
    std::size_t size = 0;
};

// DIDX entries that point inside DATA, in DIDX order.
std::vector<BankMediaEntry> bank_media_entries(const wwiser::Root& bank);

// DataChunk/pData, empty if the bank has no media.
std::span<const std::uint8_t> bank_media_payload(const wwiser::Root& bank);

// Bytes of one entry.
std::span<const std::uint8_t> bank_media_bytes(const wwiser::Root& bank, const BankMediaEntry& entry);

// Ids of the .wem whose start the bank keeps for its prefetched sources; the
// rest of the file is streamed.
std::unordered_set<std::int64_t> prefetched_media(const wwiser::Root& bank);

// Ids of the .wem the bank's sources stream from a .pck or a loose file
// (prefetched ones too), in the bank's order.
std::vector<std::int64_t> streamed_media(const wwiser::Root& bank);

// HIRC objects of a bank (HircChunk/listLoadedItem).
std::vector<const wwiser::Object*> hirc_items(const wwiser::Root& bank);

}  // namespace wwtools
