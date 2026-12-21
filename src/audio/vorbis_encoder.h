#pragma once

#include "audio/pcm.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

// aoTuV's Vorbis encoder for one sound, from its headers to the last packet:
// the packets as standard Vorbis has them, for an Ogg file or a .wem.

namespace wq::audio {

struct VorbisPacket {
    std::vector<std::uint8_t> bytes;
    long block_size = 0;
    std::int64_t granule = 0;  // frames decoded up to the end of this packet
    bool last = false;
};

class VorbisEncoder {
public:
    // `quality` from -0.1 to 1.0. Throws std::runtime_error if aoTuV refuses
    // the format.
    VorbisEncoder(int channels, int sample_rate, float quality, bool coupling = true);
    ~VorbisEncoder();
    VorbisEncoder(const VorbisEncoder&) = delete;
    VorbisEncoder& operator=(const VorbisEncoder&) = delete;

    // Identification, comment and setup.
    const std::array<std::vector<std::uint8_t>, 3>& headers() const noexcept { return headers_; }
    const std::vector<std::uint8_t>& setup_packet() const noexcept { return headers_[2]; }
    long block_size(int index) const;

    // The whole sound; it must have the encoder's channels.
    // Set `xiph_channel_order` for standard Ogg Vorbis streams (Vorbis I §4.3.9);
    // Wwise WEM Vorbis keeps WAV channel order.
    std::vector<VorbisPacket> encode(const Pcm& pcm, bool xiph_channel_order = false);

private:
    struct State;
    void drain(std::vector<VorbisPacket>& packets);

    std::unique_ptr<State> state_;
    std::array<std::vector<std::uint8_t>, 3> headers_;
};

}  // namespace wq::audio
