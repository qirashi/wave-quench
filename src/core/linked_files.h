#pragma once

#include "core/loader.h"
#include "core/workspace.h"

#include <wwiser/log.h>

#include <cstddef>
#include <filesystem>
#include <span>
#include <vector>

// Files next to opened banks that hold the rest of their streamed .wem: the
// game keeps them in a .pck or as loose <id>.wem beside the bank, and the
// bank alone plays only the prefetched start or nothing.

namespace wq {

struct LinkedFiles {
    std::vector<InputFile> packages;  // .pck with some of the .wem
    std::vector<InputFile> media;     // loose <id>.wem
    std::size_t missing = 0;          // streamed .wem of the banks no open file holds
    std::size_t found = 0;            // of them, in these files

    bool empty() const noexcept { return packages.empty() && media.empty(); }
    // The packages, then the loose .wem.
    std::vector<InputFile> inputs() const;
};

// For the banks of `workspace` at `banks`: the .pck that aren't open, in the
// folder of each bank and one level up (the banks of a language lie in a
// subfolder), whose tables list a streamed .wem of the bank that no open
// package or loose file holds; then <id>.wem in those folders for the rest.
// Only the tables of the packages are read; one that can't be read is
// logged and skipped. A file below the folder its bank was opened from
// keeps that folder as its base (InputFile::base).
LinkedFiles find_linked_files(const Workspace& workspace, std::span<const std::size_t> banks,
                              const wwiser::Logger& logger);

}  // namespace wq
