#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// The chunks of a little-endian RIFF WAVE file (WAV, .wem) and writing one.

namespace wq::audio {

struct RiffChunk {
    std::array<char, 4> tag{};
    std::span<const std::uint8_t> payload;  // "data" may end early: a prefetched start
};

// Little-endian numbers at `offset`; the caller checks the size.
std::uint16_t u16_at(std::span<const std::uint8_t> data, std::size_t offset) noexcept;
std::uint32_t u32_at(std::span<const std::uint8_t> data, std::size_t offset) noexcept;

// The four characters of `tag` at `offset`.
bool has_tag(std::span<const std::uint8_t> data, std::size_t offset, std::string_view tag) noexcept;

// The chunks in file order, also those after "data" (WAV editors put "smpl"
// and "cue " there); a "data" cut short is the last. None if the file isn't
// a RIFF WAVE.
std::vector<RiffChunk> riff_chunks(std::span<const std::uint8_t> riff);

// The payload of the first chunk with `tag`.
std::optional<std::span<const std::uint8_t>> riff_chunk(std::span<const std::uint8_t> riff, std::string_view tag);

// A chunk with its header, padded to an even size.
std::vector<std::uint8_t> chunk_bytes(std::string_view tag, std::span<const std::uint8_t> payload);

// "RIFF", "WAVE", `chunks` (made with chunk_bytes) and "data" last, not
// padded, as Wwise writes a .wem. Throws std::runtime_error if it is too big.
std::vector<std::uint8_t> riff_wave(std::span<const std::uint8_t> chunks, std::span<const std::uint8_t> data);

}  // namespace wq::audio
