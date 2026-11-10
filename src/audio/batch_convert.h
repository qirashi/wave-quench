#pragma once

#include "audio/sound_format.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

// Converting sound files into another format, many at once: the converter
// of the utilities and of `WaveQuenchCLI convert`.

namespace wwtools::audio {

struct ConvertJob {
    std::filesystem::path source;
    std::filesystem::path target;
};

// Through "<file>.part", so a failed write leaves no broken file. Creates
// the folders. Throws std::runtime_error or std::filesystem::filesystem_error.
void write_whole_file(const std::filesystem::path& file, std::span<const std::uint8_t> data);

// Whether the decoder reads it: .wem or one of sound_extensions().
bool is_sound_file(const std::filesystem::path& path);

// Sound files of `input` (and its subfolders if `recursive`), each going to
// the same place under `output` with the format's extension. Sorted by path.
// Throws std::filesystem::filesystem_error if `input` can't be read.
std::vector<ConvertJob> plan_folder(const std::filesystem::path& input, const std::filesystem::path& output,
                                    SoundFormat format, bool recursive);

// Files and folders as given on the command line: a single folder is
// planned as above; among several, each goes into a folder of its name; a
// file goes straight into `output`.
std::vector<ConvertJob> plan_inputs(std::span<const std::filesystem::path> inputs,
                                    const std::filesystem::path& output, SoundFormat format, bool recursive);

struct ConvertFailure {
    std::filesystem::path source;
    std::string error;
};

struct ConvertReport {
    std::size_t converted = 0;
    std::size_t skipped = 0;  // the target existed
    std::vector<ConvertFailure> failures;
    bool cancelled = false;
};

// Called from the worker threads, one at a time.
using ConvertProgress = std::function<void(std::size_t done, std::size_t total)>;

// Errors of single files go into the report; the others are thrown.
ConvertReport convert_files(std::span<const ConvertJob> jobs, const EncodeSettings& settings, bool overwrite,
                            const ConvertProgress& progress = {}, std::stop_token stop = {});

}  // namespace wwtools::audio
