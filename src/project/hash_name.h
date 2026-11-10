#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Names for IDs whose name is unknown. Events, busses and game syncs get
// the FNV-1 hash of their name as ID, so a made-up name would change
// the ID and the game would no longer find the object. FNV-1 can be undone
// step by step, so a meet-in-the-middle search finds a short name with the
// same hash: "id_<7 chars>_<id>". Its hash is the original ID.

namespace wq::project {

class HashNameFinder {
public:
    // A name whose FNV hash (of the lowercase name) is `id`. Built
    // lazily: the first call fills a table of 1.9 million hashes.
    std::optional<std::string> find(std::uint32_t id);

private:
    void build_table();

    struct Entry {
        std::uint32_t hash;
        std::uint32_t index;  // of the 4-char middle part
    };
    std::vector<Entry> table_;  // sorted by hash
};

}  // namespace wq::project
