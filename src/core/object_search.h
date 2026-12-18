#pragma once

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Objects of the open banks by their settings: what loops, what plays on a
// bus, the sources kept one way, any setting of core/property_table.h.

namespace wq {

enum class SearchKind : std::uint8_t { Loop, Bus, Storage, Property };  // in the order of the window
enum class Compare : std::uint8_t { InBank, Equal, NotEqual, Greater, Less, Any };  // Any: not in the window

struct SearchQuery {
    SearchKind kind = SearchKind::Loop;
    std::int64_t bus = 0;
    bool inherited = false;  // Bus: the objects that take it from a parent too
    wwiser::MediaStorage storage = wwiser::MediaStorage::Streamed;
    std::string property;  // Property: the name of the table ("Volume", "bKillNewest")
    Compare compare = Compare::InBank;
    double number = 0;
};

struct SearchHit {
    const wwiser::Object* object = nullptr;
    wwiser::FieldRef field{};                // the value found, when a field holds it
    std::optional<double> number{};          // the value found: loops (0 forever), a property
    const wwiser::Object* from = nullptr;  // Bus: the parent it takes the bus from; nullptr: its own
    std::vector<std::int64_t> media{};       // Storage: its .wem kept that way
};

// Loop: sounds with a loop count other than 1 (or a random one), Random and
// Sequence containers looping their rounds, music playlists with a looping
// item. Bus: audio objects whose OverrideBusId is the bus; with `inherited`
// those without one under a parent that sets it too. Storage: sounds and
// music tracks with a source kept that way. Property: objects with the
// setting in the bank (InBank) or a value (the default if the bank leaves it
// out) compared to `number`, or any value (Any). In the order of the
// hierarchy (bank order).
std::vector<SearchHit> search_objects(const wwiser::Hierarchy& hierarchy, const SearchQuery& query);

// The hit of one object, as search_objects finds it.
std::optional<SearchHit> search_object(const wwiser::Hierarchy& hierarchy, const wwiser::Object& object,
                                       const SearchQuery& query);

}  // namespace wq
