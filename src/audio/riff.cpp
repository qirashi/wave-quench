#include "audio/riff.h"

#include "audio/bits.h"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace wq::audio {
namespace {

constexpr std::size_t kRiffHeader = 12;  // "RIFF", size, "WAVE"
constexpr std::size_t kChunkHeader = 8;

std::array<char, 4> tag_at(std::span<const std::uint8_t> data, std::size_t offset) {
    std::array<char, 4> tag{};
    std::copy_n(data.begin() + static_cast<std::ptrdiff_t>(offset), 4, tag.begin());
    return tag;
}

void put_tag(ByteWriter& out, std::string_view tag) {
    for (const char c : tag) {
        out.u8(static_cast<std::uint8_t>(c));
    }
}

}  // namespace

std::uint16_t u16_at(std::span<const std::uint8_t> data, std::size_t offset) noexcept {
    return static_cast<std::uint16_t>(data[offset] | (data[offset + 1] << 8));
}

std::uint32_t u32_at(std::span<const std::uint8_t> data, std::size_t offset) noexcept {
    std::uint32_t value = 0;
    for (std::size_t i = 4; i-- > 0;) {
        value = (value << 8) | data[offset + i];
    }
    return value;
}

bool has_tag(std::span<const std::uint8_t> data, std::size_t offset, std::string_view tag) noexcept {
    return offset + 4 <= data.size() &&
           std::equal(tag.begin(), tag.end(), data.begin() + static_cast<std::ptrdiff_t>(offset),
                      [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; });
}

std::vector<RiffChunk> riff_chunks(std::span<const std::uint8_t> riff) {
    std::vector<RiffChunk> chunks;
    if (riff.size() < kRiffHeader || !has_tag(riff, 0, "RIFF") || !has_tag(riff, 8, "WAVE")) {
        return chunks;
    }
    std::size_t offset = kRiffHeader;
    while (offset + kChunkHeader <= riff.size()) {
        const std::size_t size = u32_at(riff, offset + 4);
        const std::size_t payload = offset + kChunkHeader;
        const bool cut = size > riff.size() - payload;
        if (cut && !has_tag(riff, offset, "data")) {
            break;
        }
        chunks.push_back({tag_at(riff, offset), riff.subspan(payload, std::min(size, riff.size() - payload))});
        if (cut) {
            break;
        }
        offset = payload + size + (size & 1);  // chunks are padded to even sizes
    }
    return chunks;
}

std::optional<std::span<const std::uint8_t>> riff_chunk(std::span<const std::uint8_t> riff, std::string_view tag) {
    for (const auto& chunk : riff_chunks(riff)) {
        if (std::string_view(chunk.tag.data(), chunk.tag.size()) == tag) {
            return chunk.payload;
        }
    }
    return std::nullopt;
}

std::vector<std::uint8_t> chunk_bytes(std::string_view tag, std::span<const std::uint8_t> payload) {
    if (payload.size() > std::numeric_limits<std::uint32_t>::max() - 1) {
        throw std::runtime_error("a RIFF chunk is too big");
    }
    std::vector<std::uint8_t> chunk;
    chunk.reserve(kChunkHeader + payload.size() + 1);
    ByteWriter out(chunk);
    put_tag(out, tag);
    out.u32(static_cast<std::uint32_t>(payload.size()));
    out.raw(payload);
    if (payload.size() % 2 != 0) {
        out.u8(0);
    }
    return chunk;
}

std::vector<std::uint8_t> riff_wave(std::span<const std::uint8_t> chunks, std::span<const std::uint8_t> data) {
    // Do not pad the trailing data chunk: Wwise CAkSrcBankVorbis requires
    // uMediaSize == data_offset + data_size (chunks before data are padded by chunk_bytes).
    const std::size_t riff_size = 4 + chunks.size() + kChunkHeader + data.size();
    if (riff_size > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("the sound is too long for a .wem");
    }
    std::vector<std::uint8_t> wem;
    wem.reserve(kChunkHeader + riff_size);
    ByteWriter out(wem);
    out.tag("RIFF");
    out.u32(static_cast<std::uint32_t>(riff_size));
    out.tag("WAVE");
    out.raw(chunks);
    out.tag("data");
    out.u32(static_cast<std::uint32_t>(data.size()));
    out.raw(data);
    return wem;
}

}  // namespace wq::audio
