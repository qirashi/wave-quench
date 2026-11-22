#pragma once

#include <wwiser/node.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// A field of a bank by names, not by the places of its nodes: the HIRC
// object it is in by id, then the names of the nodes down to it. It is found
// again in another version of the bank, where the objects and lists before
// it may be others.

namespace wq {

struct FieldPath {
    std::optional<std::int64_t> object;  // HIRC object: the steps start at it; none: at the root
    std::vector<std::string> steps;      // "name", or "name#2": the third node of that name among its siblings
    std::optional<std::size_t> part;     // a part of the field (a bit)

    friend bool operator==(const FieldPath&, const FieldPath&) = default;
};

FieldPath field_path_of(const wwiser::FieldRef& value);

// The value at `path`; empty if the bank has nothing there.
wwiser::FieldRef field_at(const wwiser::Root& bank, const FieldPath& path);

// The HIRC object of the bank with that id; nullptr if there's none.
const wwiser::Object* hirc_object(const wwiser::Root& bank, std::int64_t id);

}  // namespace wq
