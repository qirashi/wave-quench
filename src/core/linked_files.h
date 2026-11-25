#pragma once

#include "core/loader.h"
#include "core/workspace.h"

#include <wwiser/log.h>

#include <cstddef>
#include <filesystem>
#include <span>
#include <stop_token>
#include <vector>

// Files next to opened banks that hold the rest of their streamed .wem: the
// game keeps them in a .pck or as loose <id>.wem beside the bank, and the
// bank alone plays only the prefetched start or nothing. A game may also keep
// the .wem of in-memory sources outside the banks (Unreal's event packages).

namespace wq {

struct LinkedFiles {
    std::vector<InputFile> packages;  // .pck with some of the .wem
    std::vector<InputFile> media;     // loose <id>.wem
    std::size_t missing = 0;          // .wem the banks play that no open file holds
    std::size_t found = 0;            // of them, in these files

    bool empty() const noexcept { return packages.empty() && media.empty(); }
    // The packages, then the loose .wem.
    std::vector<InputFile> inputs() const;
};

// For the banks of `workspace` at `banks`: the .pck that aren't open, in the
// folder of each bank and one level up (the banks of a language lie in a
// subfolder), whose tables list a streamed .wem of the bank that no open
// package or loose file holds; then <id>.wem in those folders for the rest,
// and for the in-memory .wem no open file holds.
// Only the tables of the packages are read; one that can't be read is
// logged and skipped. A file below the folder its bank was opened from
// keeps that folder as its base (InputFile::base).
LinkedFiles find_linked_files(const Workspace& workspace, std::span<const std::size_t> banks,
                              const wwiser::Logger& logger);

// The banks next to the open ones (in the folder of each open bank and one
// up) that aren't open and keep or play some of the .wem of `ids`: a game
// keeps one .wem in many banks (Unreal's event packages: in every bank of an
// event that plays it), and a replacement has to reach them all. A quick
// pass looks for the ids in the bytes of each bank without its DATA; the
// banks where one turns up are parsed, and those whose sources or DIDX name
// one are kept. A bank that can't be read is logged and skipped. Stopped,
// it finds nothing.
LoadBatch load_sharing_banks(const Workspace& workspace, std::span<const std::int64_t> ids,
                             const wwiser::Logger& logger, std::stop_token stop = {});

}  // namespace wq
