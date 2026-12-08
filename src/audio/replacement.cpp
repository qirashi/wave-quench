#include "audio/replacement.h"

#include "audio/wem_encoder.h"
#include "core/strings.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <format>
#include <stdexcept>
#include <string>
#include <tuple>

namespace wq::audio {
namespace {

// What vgmstream reads itself (WAV, Ogg) and through FFmpeg.
constexpr std::array<std::string_view, 10> kSoundExtensions{"wav", "ogg", "flac", "mp3", "m4a",
                                                            "aac", "opus", "wma", "aiff", "aif"};

std::string extension_of(const std::filesystem::path& path) {
    auto extension = wwiser::path_to_utf8(path.extension());
    if (!extension.empty()) {
        extension.erase(0, 1);
    }
    return lowercase(extension);
}

std::optional<MediaLocation> encoding_copy(const Workspace& workspace, std::int64_t id, const ReplaceScope& scope) {
    if (!scope.package_language && !scope.language) {
        return workspace.preferred_copy(id);
    }
    const auto copies = workspace.copies_to_replace(id, scope);
    const auto order = [&](const MediaLocation& copy) {
        const bool matches = scope.package_language
                                 ? copy.file.kind == FileKind::Package && copy.language == *scope.package_language
                                 : workspace.copy_language(copy) == *scope.language;
        return std::tuple(copy.prefetch, !matches);
    };
    const auto copy = std::ranges::min_element(copies, {}, order);
    return copy != copies.end() ? std::optional(*copy) : std::nullopt;
}

}  // namespace

std::span<const std::string_view> sound_extensions() noexcept {
    return kSoundExtensions;
}

bool is_replacement_file(const std::filesystem::path& path) {
    const auto extension = extension_of(path);
    return extension == "wem" || std::ranges::find(kSoundExtensions, extension) != kSoundExtensions.end();
}

std::vector<std::uint8_t> original_wem(const Workspace& workspace, std::int64_t id, const ReplaceScope& scope) {
    const auto copy = encoding_copy(workspace, id, scope);
    if (!copy) {
        throw std::runtime_error(std::format("{}.wem isn't in the open files", id));
    }
    // The change keeps the original bytes for this copy.
    for (const auto& change : workspace.changes()) {
        if (change.kind == ChangeKind::Media && change.location.id == id && change.location.file == copy->file &&
            change.location.language == copy->language) {
            return change.original;
        }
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
    const auto original = is_wem_file(path) ? std::vector<std::uint8_t>{} : original_wem(workspace, id);
    return encode_replacement(original, std::move(file), path);
}

}  // namespace wq::audio
