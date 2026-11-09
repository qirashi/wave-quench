#pragma once

#include "audio/batch_convert.h"
#include "core/workspace.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

// Many .wem replaced at once, from a folder of sounds: its files, and their
// new .wem made on all cores before the workspace takes them
// (Workspace::replace_media). Matching files to .wem: core/replace_matching.h.

namespace wwtools::audio {

// Files of `folder` (and its subfolders if `recursive`) a .wem can be made
// from, sorted. Throws std::filesystem::filesystem_error if it can't be read.
std::vector<std::filesystem::path> replacement_files(const std::filesystem::path& folder, bool recursive);

struct ReplaceJob {
    std::filesystem::path file;
    std::int64_t id = 0;
    std::optional<std::uint32_t> language;  // only that language in packages
};

struct ReplaceFailure {
    std::filesystem::path file;
    std::int64_t id = 0;
    std::string error;
};

struct PreparedReplacements {
    std::vector<MediaReplacement> ready;  // in the order of the jobs
    std::vector<ReplaceFailure> failures;
    bool cancelled = false;
};

// Reads each file and encodes it like the original of its .wem (a .wem is
// taken as it is). Reads the workspace without changing it, so it may run on
// a worker while the window waits. Errors of single files go into the report.
PreparedReplacements prepare_replacements(const Workspace& workspace, std::span<const ReplaceJob> jobs,
                                          const ConvertProgress& progress = {}, std::stop_token stop = {});

}  // namespace wwtools::audio
