#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// A Wwise Vorbis .wem (the "fmt " of 0x42 bytes, Wwise 2012 and later): what
// a new one takes from the original, and writing it from packets.
//
// The fields of the header and the seek table follow what Wwise writes, as
// read from the .wem of the game:
// - the codebook hash is FNV-1 of the setup, the decoder's memory sizes
//   depend only on the setup;
// - the last granule extra is what the blocks decode past the frames;
// - a seek table entry starts a packet at least the granularity after the
//   previous entry, as distances in frames and bytes from the setup.

namespace wwtools::audio {

struct WemVorbisFormat {
    int channels = 0;
    int sample_rate = 0;
    std::uint32_t channel_config = 0;   // Wwise AkChannelConfig
    std::vector<std::uint8_t> setup;    // the setup packet as stored
    std::uint8_t small_block = 0;       // log2 of the block sizes
    std::uint8_t large_block = 0;
    std::uint32_t decode_alloc = 0;
    std::uint32_t decode_alloc_x64 = 0;
    std::uint32_t setup_hash = 0;
    std::optional<std::uint32_t> seek_granularity;  // frames; none: no seek table
};

// A packet as Wwise stores it: without the packet type and window flags.
struct WemVorbisPacket {
    std::vector<std::uint8_t> bytes;
    bool long_block = false;
};

// Throws std::runtime_error if the data isn't a whole Wwise Vorbis .wem of
// this kind.
WemVorbisFormat read_wem_vorbis_format(std::span<const std::uint8_t> wem);

std::uint32_t setup_hash(std::span<const std::uint8_t> setup) noexcept;

// The .wem: "fmt " and "data" only (markers, loop regions and analysis data
// of the original don't fit another sound). Throws std::runtime_error if a
// packet or the file is too big for its fields.
std::vector<std::uint8_t> write_wem_vorbis(const WemVorbisFormat& format, std::span<const WemVorbisPacket> packets,
                                           std::uint32_t frames);

}  // namespace wwtools::audio
