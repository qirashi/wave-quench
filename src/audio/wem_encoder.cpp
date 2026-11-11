#include "audio/wem_encoder.h"

#include "audio/bits.h"
#include "audio/decoder.h"
#include "audio/vorbis_encoder.h"
#include "audio/wem_decoder_memory.h"
#include "audio/wem_setup.h"
#include "audio/wem_vorbis.h"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace wq::audio {
namespace {

// The game's sounds use 0.7; the others are tried if it doesn't give the setup.
constexpr std::array kQualities{0.7f, 0.6f, 0.8f, 0.5f, 0.9f, 0.4f, 1.0f, 0.3f, 0.2f, 0.1f, 0.0f};

// Wwise's default seek table step, in frames.
constexpr std::uint32_t kWwiseSeekGranularity = 16384;

std::uint8_t block_exponent(long size) {
    return static_cast<std::uint8_t>(bit_length(static_cast<std::uint32_t>(size)) - 1);
}

// The setup of aoTuV at that quality, if it's the original's.
std::optional<WemSetup> setup_at(const WemVorbisFormat& format, const VorbisEncoder& encoder) {
    if (block_exponent(encoder.block_size(0)) != format.small_block ||
        block_exponent(encoder.block_size(1)) != format.large_block) {
        return std::nullopt;
    }
    try {
        auto setup = to_wem_setup(encoder.setup_packet(), format.channels);
        if (setup.bytes == format.setup) {
            return setup;
        }
    } catch (const std::runtime_error&) {
        return std::nullopt;  // a codebook .wem doesn't have: another quality
    }
    return std::nullopt;
}

// Without the packet type bit and, in a long block, the window flags of its
// neighbours: the decoder finds them from the modes of the packets around.
WemVorbisPacket to_wem_packet(const VorbisPacket& packet, const WemSetup& setup) {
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

void check_length(const Pcm& pcm) {
    if (pcm.frames() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("the sound is too long for a .wem");
    }
}

std::vector<std::uint8_t> encode_packets(const WemVorbisFormat& format, VorbisEncoder& encoder, const WemSetup& setup,
                                         const Pcm& pcm) {
    std::vector<WemVorbisPacket> packets;
    for (const auto& packet : encoder.encode(pcm)) {
        packets.push_back(to_wem_packet(packet, setup));
    }
    return write_wem_vorbis(format, packets, static_cast<std::uint32_t>(pcm.frames()));
}

// AkChannelConfig: the count, the standard type and the speakers (front
// centre for mono, front left and right for stereo).
std::uint32_t channel_config(int channels) {
    constexpr std::uint32_t kStandard = 1;
    const std::uint32_t speakers = channels == 1 ? 0x4 : 0x3;
    return (speakers << 12) | (kStandard << 8) | static_cast<std::uint32_t>(channels);
}

}  // namespace

std::vector<std::uint8_t> encode_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    const WemVorbisFormat format = read_wem_vorbis_format(original_wem);
    if (pcm.channels != format.channels || pcm.sample_rate != format.sample_rate) {
        throw std::invalid_argument("the sound must have the channels and the sample rate of the original");
    }
    check_length(pcm);
    for (const float quality : kQualities) {
        VorbisEncoder encoder(format.channels, format.sample_rate, quality);
        const auto setup = setup_at(format, encoder);
        if (setup) {
            return encode_packets(format, encoder, *setup, pcm);
        }
    }
    throw std::runtime_error("aoTuV doesn't give the Vorbis setup of the original at any quality");
}

std::vector<std::uint8_t> encode_wem(const Pcm& pcm, int quality) {
    if (pcm.channels != 1 && pcm.channels != 2) {
        throw std::invalid_argument("a .wem is made mono or stereo so far: choose the channels");
    }
    if (pcm.sample_rate < kMinWemSampleRate || pcm.sample_rate > kMaxWemSampleRate) {
        throw std::invalid_argument("a Vorbis .wem is from 8000 to 48000 Hz");
    }
    if (quality < kMinWemQuality || quality > kMaxWemQuality) {
        throw std::invalid_argument("the .wem quality is a whole number from 0 to 10");
    }
    check_length(pcm);
    VorbisEncoder encoder(pcm.channels, pcm.sample_rate, static_cast<float>(quality) / 10.0f);
    const long small_block = encoder.block_size(0);
    const long large_block = encoder.block_size(1);
    const auto memory = wem_decoder_memory(pcm.channels, small_block, large_block, quality);
    if (!memory) {
        throw std::invalid_argument(std::format(
            "Wwise's decoder memory for {} at quality {} and {} Hz isn't known: take quality 2 or higher",
            pcm.channels == 1 ? "mono" : "stereo", quality, pcm.sample_rate));
    }
    const WemSetup setup = to_wem_setup(encoder.setup_packet(), pcm.channels);

    WemVorbisFormat format;
    format.channels = pcm.channels;
    format.sample_rate = pcm.sample_rate;
    format.channel_config = channel_config(pcm.channels);
    format.setup = setup.bytes;
    format.small_block = block_exponent(small_block);
    format.large_block = block_exponent(large_block);
    format.decode_alloc = memory->x86;
    format.decode_alloc_x64 = memory->x64;
    format.setup_hash = setup_hash(setup.bytes);
    format.seek_granularity = kWwiseSeekGranularity;
    return encode_packets(format, encoder, setup, pcm);
}

std::vector<std::uint8_t> convert_like(std::span<const std::uint8_t> original_wem, std::vector<std::uint8_t> sound,
                                       const std::string& name) {
    const WemVorbisFormat format = read_wem_vorbis_format(original_wem);
    Decoder decoder(std::move(sound), name);
    const Pcm pcm = decode_all(decoder);
    return encode_like(original_wem, with_format(pcm, format.channels, format.sample_rate));
}

}  // namespace wq::audio
