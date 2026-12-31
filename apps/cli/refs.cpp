// wave-quench-cli refs: list incoming references to an object or media ID and loaded media copies.

#include "commands.h"

#include "core/node_text.h"

#include <wwiser/hierarchy.h>

#include <format>
#include <iostream>
#include <string>

namespace wq::cli {
namespace {

std::string object_label(const wwiser::Object& object) {
    const auto id = wwiser::Hierarchy::id(object).value_or(0);
    const auto name = wq::object_name(object);
    return name.empty() ? std::format("{} {}", wq::object_kind(object), id)
                        : std::format("{} {} {}", wq::object_kind(object), id, name);
}

}  // namespace

int refs(const wq::Workspace& workspace, const Options& options) {
    if (!options.id) {
        return usage();
    }
    const auto references = workspace.references(*options.id);
    for (const auto& ref : references) {
        std::cout << std::format("{}\t{}\t{}\n", ref.object->root().filename(), object_label(*ref.object),
                                 ref.field->name());
    }
    const auto copies = workspace.locate_media(*options.id);
    for (const auto& copy : copies) {
        std::cout << std::format("{}\tmedia {}.wem\t{} bytes{}\n", workspace.location_name(copy), copy.id, copy.size,
                                 copy.prefetch ? " (prefetch)" : "");
    }
    if (copies.empty()) {
        std::cout << std::format("{} references\n", references.size());
    } else {
        std::cout << std::format("{} references, {} media copies\n", references.size(), copies.size());
    }
    return (references.empty() && copies.empty()) ? 1 : 0;
}

}  // namespace wq::cli
