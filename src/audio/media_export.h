#pragma once

#include "audio/batch_convert.h"
#include "audio/sound_format.h"
#include "core/workspace.h"

#include <wwiser/node.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

// The .wem of the open files taken out into a folder: as they are or in a
// usual format, named by id or by what plays them.

namespace wq::audio {

struct MediaJob {
    std::filesystem::path folder;  // under the output folder
    std::int64_t id = 0;
    std::optional<MediaLocation> location;  // a copy of its own; else the whole copy if one is loaded
};

// Every .wem a bank holds or streams, into a folder named after the bank.
std::vector<MediaJob> bank_media_jobs(const Workspace& workspace, std::span<const wwiser::Root* const> banks);

// All banks as above, then the copies of packages and loose .wem none of
// them took ("<package>/<language>/", loose ones at the top).
std::vector<MediaJob> all_media_jobs(const Workspace& workspace);

// Loose ids, into the output folder itself.
std::vector<MediaJob> id_media_jobs(std::span<const std::int64_t> ids);

enum class MediaNaming : std::uint8_t { Id, Readable };

// Convert a WEM, using stereo for multichannel sources when exporting MP3
// without a channel override.
std::vector<std::uint8_t> transcode_media(std::vector<std::uint8_t> bytes, std::int64_t id, EncodeSettings settings);

struct MediaExportOptions {
    std::filesystem::path folder;
    std::optional<EncodeSettings> encode;  // none: the .wem as it is
    MediaNaming naming = MediaNaming::Id;
    bool source_subfolders = false;  // place files under original .wav subfolders from reports
};

struct MediaFailure {
    std::int64_t id = 0;
    std::string error;
};

struct MediaExportReport {
    std::size_t written = 0;
    std::size_t partial = 0;  // only the start the bank keeps: the .pck with the rest isn't open
    std::size_t missing = 0;  // streamed from a file that isn't open
    std::vector<MediaFailure> failures;
    bool cancelled = false;
};

// Reads `workspace` from the worker threads one at a time; it must not
// change meanwhile. Existing files are overwritten.
MediaExportReport export_media(const Workspace& workspace, std::span<const MediaJob> jobs,
                               const MediaExportOptions& options, const ConvertProgress& progress = {},
                               std::stop_token stop = {});

}  // namespace wq::audio
