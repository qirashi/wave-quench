#include "audio/replacement.h"

#include "audio/wem_encoder.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <stdexcept>
#include <string>

namespace wwtools::audio {
namespace {

// What vgmstream reads itself (WAV, Ogg) and through FFmpeg.
constexpr std::array<std::string_view, 10> kSoundExtensions{"wav", "ogg", "flac", "mp3", "m4a",
                                                            "aac", "opus", "wma", "aiff", "aif"};

std::string extension_of(const std::filesystem::path& path) {
    auto extension = wwiser::path_to_utf8(path.extension());
    if (!extension.empty()) {
        extension.erase(0, 1);
    }
    std::ranges::transform(extension, extension.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension;
}

}  // namespace

std::span<const std::string_view> sound_extensions() noexcept {
    return kSoundExtensions;
}

bool is_replacement_file(const std::filesystem::path& path) {
    const auto extension = extension_of(path);
    return extension == "wem" || std::ranges::find(kSoundExtensions, extension) != kSoundExtensions.end();
}

std::vector<std::uint8_t> original_wem(const Workspace& workspace, std::int64_t id) {
    // Of a replaced .wem the original is kept with the change.
    for (const auto& change : workspace.changes()) {
        if (change.kind == ChangeKind::Media && change.location.id == id) {
            return change.original;
        }
    }
    const auto copy = workspace.preferred_copy(id);
    if (!copy) {
        throw std::runtime_error(std::format("{}.wem isn't in the open files", id));
    }
    return workspace.media_bytes(*copy);
}

bool is_wem_file(const std::filesystem::path& path) {
    return extension_of(path) == "wem";
}

std::vector<std::uint8_t> encode_replacement(std::span<const std::uint8_t> original, std::vector<std::uint8_t> file,
                                             const std::filesystem::path& path) {
    if (is_wem_file(path)) {
        return file;
    }
    return convert_like(original, std::move(file), wwiser::path_to_utf8(path.filename()));
}

std::vector<std::uint8_t> replacement_wem(const Workspace& workspace, std::int64_t id, std::vector<std::uint8_t> file,
                                          const std::filesystem::path& path) {
    if (is_wem_file(path)) {
        return file;
    }
    return encode_replacement(original_wem(workspace, id), std::move(file), path);
}

}  // namespace wwtools::audio
