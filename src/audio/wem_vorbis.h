#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// A Vorbis .wem (the "fmt " of 0x42 bytes, 2012 and later): what
// a new one takes from the original, and writing it from packets.
//
// The fields of the header and the seek table are as the .wem of the game
// have them:
// - the codebook hash is FNV-1 of the setup, the decoder's memory sizes
//   depend only on the setup;
// - the last granule extra is what the blocks decode past the frames;
// - a seek table entry starts a packet at least the granularity after the
//   previous entry, as distances in frames and bytes from the setup.

namespace wq::audio {

struct WemVorbisFormat {
    int channels = 0;
    int sample_rate = 0;
    std::uint32_t channel_config = 0;  // AkChannelConfig
    std::vector<std::uint8_t> setup;   // the setup packet as stored
    std::uint8_t small_block = 0;      // log2 of the block sizes
    std::uint8_t large_block = 0;
    std::uint32_t decode_alloc = 0;
    std::uint32_t decode_alloc_x64 = 0;
    std::uint32_t setup_hash = 0;
    std::optional<std::uint32_t> seek_granularity;  // frames; none: no seek table
};

// A packet as a .wem stores it: without the packet type and window flags.
struct WemVorbisPacket {
    std::vector<std::uint8_t> bytes;
    bool long_block = false;
};

// Throws std::runtime_error if the data isn't a whole Vorbis .wem of
// this kind.
WemVorbisFormat read_wem_vorbis_format(std::span<const std::uint8_t> wem);

// The audio packets of the .wem as stored, without their sizes: up to the
// end of the data, or of a prefetched start (the whole packets in it).
// Throws std::runtime_error if it isn't a Vorbis .wem of this kind.
std::vector<std::span<const std::uint8_t>> read_wem_vorbis_packets(std::span<const std::uint8_t> wem);

std::uint32_t setup_hash(std::span<const std::uint8_t> setup) noexcept;

// The .wem: "fmt ", the loop in "smpl" if there is one, optional analysis
// data in "akd ", the markers and "data". The loop
// of "fmt " is in packets: from the last one decoding up to its start, to the
// first one decoding to its end, with the frames to skip at both; without
// a loop, the whole sound. Throws std::runtime_error if a packet or the file
// is too big for its fields.
std::vector<std::uint8_t> write_wem_vorbis(const WemVorbisFormat& format, std::span<const WemVorbisPacket> packets,
                                           std::uint32_t frames, std::optional<PcmLoop> loop = std::nullopt,
                                           std::span<const PcmMarker> markers = {},
                                           std::span<const std::uint8_t> akd = {});

}  // namespace wq::audio
