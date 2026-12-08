#pragma once

#include "core/workspace.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>
#include <vector>

// What takes the place of a .wem of the open files: a .wem as it is, any
// other sound (WAV, Ogg, FLAC, MP3...) encoded like the original.

namespace wq::audio {

// Extensions of the sounds a .wem is made from, without the dot.
std::span<const std::string_view> sound_extensions() noexcept;

// A .wem or one of those sounds, by the extension.
bool is_replacement_file(const std::filesystem::path& path);
// A .wem: replaces as it is, without encoding.
bool is_wem_file(const std::filesystem::path& path);

// The original .wem of the replacement scope: its whole copy or its start.
// Throws std::runtime_error if it isn't loaded.
std::vector<std::uint8_t> original_wem(const Workspace& workspace, std::int64_t id, const ReplaceScope& scope = {});

// The .wem of `file` (named `path`): a .wem as it is, another sound encoded
// like `original`. Throws std::runtime_error if it can't be read or encoded.
std::vector<std::uint8_t> encode_replacement(std::span<const std::uint8_t> original, std::vector<std::uint8_t> file,
                                             const std::filesystem::path& path);

// The same with the original of `id`.
// Throws std::runtime_error if the sound can't be read or encoded.
std::vector<std::uint8_t> replacement_wem(const Workspace& workspace, std::int64_t id, std::vector<std::uint8_t> file,
                                          const std::filesystem::path& path);

}  // namespace wq::audio
