#pragma once

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <cstdint>
#include <unordered_set>
#include <vector>

// The .wem a bank streams. Its in-bank .wem: wwiser::bank_media and media_bytes.

namespace wq {

// Ids of the .wem whose start the bank keeps for its prefetched sources; the
// rest of the file is streamed.
std::unordered_set<std::int64_t> prefetched_media(const wwiser::Root& bank);

// Ids of the .wem the bank's sources stream from a .pck or a loose file
// (prefetched ones too), in the bank's order.
std::vector<std::int64_t> streamed_media(const wwiser::Root& bank);

}  // namespace wq
