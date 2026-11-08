#include "audio/wem_encoder.hpp"

#include "audio/bits.hpp"
#include "audio/decoder.hpp"
#include "audio/vorbis_encoder.hpp"
#include "audio/wem_vorbis.hpp"
#include "audio/wwise_setup.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace wwtools::audio {
namespace {

// The game's sounds use 0.7; the others are tried if it doesn't give the setup.
constexpr std::array kQualities{0.7f, 0.6f, 0.8f, 0.5f, 0.9f, 0.4f, 1.0f, 0.3f, 0.2f, 0.1f, 0.0f};

std::uint8_t block_exponent(long size) {
    return static_cast<std::uint8_t>(bit_length(static_cast<std::uint32_t>(size)) - 1);
}

// The setup of aoTuV at that quality, if it's the original's.
std::optional<WwiseSetup> setup_at(const WemVorbisFormat& format, const VorbisEncoder& encoder) {
    if (block_exponent(encoder.block_size(0)) != format.small_block ||
        block_exponent(encoder.block_size(1)) != format.large_block) {
        return std::nullopt;
    }
    try {
        auto setup = to_wwise_setup(encoder.setup_packet(), format.channels);
        if (setup.bytes == format.setup) {
            return setup;
        }
    } catch (const std::runtime_error&) {
        // a codebook Wwise doesn't have: another quality
    }
    return std::nullopt;
}

// Without the packet type bit and, in a long block, the window flags of its
// neighbours: Wwise finds them from the modes of the packets around.
WemVorbisPacket to_wwise_packet(const VorbisPacket& packet, const WwiseSetup& setup) {
    BitReader in(packet.bytes);
    if (in.get(1) != 0) {
        throw std::runtime_error("aoTuV gave a packet that isn't audio");
    }
    const auto mode = in.get(setup.mode_bits);
    if (mode >= setup.long_modes.size()) {
        throw std::runtime_error("aoTuV gave a packet of an unknown mode");
    }
    const bool long_block = setup.long_modes[mode];
    if (long_block) {
        in.get(2);
    }
    BitWriter out;
    out.put(setup.mode_bits, mode);
    while (in.position() < in.size()) {
        const auto bits = static_cast<int>(std::min<std::size_t>(32, in.size() - in.position()));
        out.put(bits, in.get(bits));
    }
    return {out.take(), long_block};
}

}  // namespace

std::vector<std::uint8_t> encode_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    const WemVorbisFormat format = read_wem_vorbis_format(original_wem);
    if (pcm.channels != format.channels || pcm.sample_rate != format.sample_rate) {
        throw std::invalid_argument("the sound must have the channels and the sample rate of the original");
    }
    if (pcm.frames() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("the sound is too long for a .wem");
    }
    for (const float quality : kQualities) {
        VorbisEncoder encoder(format.channels, format.sample_rate, quality);
        const auto setup = setup_at(format, encoder);
        if (!setup) {
            continue;
        }
        std::vector<WemVorbisPacket> packets;
        for (const auto& packet : encoder.encode(pcm)) {
            packets.push_back(to_wwise_packet(packet, *setup));
        }
        return write_wem_vorbis(format, packets, static_cast<std::uint32_t>(pcm.frames()));
    }
    throw std::runtime_error("aoTuV doesn't give the Vorbis setup of the original at any quality");
}

std::vector<std::uint8_t> convert_like(std::span<const std::uint8_t> original_wem, std::vector<std::uint8_t> sound,
                                       const std::string& name) {
    const WemVorbisFormat format = read_wem_vorbis_format(original_wem);
    Decoder decoder(std::move(sound), name);
    const Pcm pcm = decode_all(decoder);
    return encode_like(original_wem, with_format(pcm, format.channels, format.sample_rate));
}

}  // namespace wwtools::audio
