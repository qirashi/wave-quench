#include "audio/wem_encoder.h"

#include "audio/bits.h"
#include "audio/decoder.h"
#include "audio/riff.h"
#include "audio/riff_markers.h"
#include "audio/vorbis_encoder.h"
#include "audio/wem_analysis.h"
#include "audio/wem_decoder_memory.h"
#include "audio/wem_format.h"
#include "audio/wem_opus.h"
#include "audio/wem_pcm.h"
#include "audio/wem_setup.h"
#include "audio/wem_vorbis.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace wq::audio {
namespace {

// Most sounds of the games use 0.7: the quality when the original can't be
// measured.
constexpr float kUsualQuality = 0.7f;
// As much of the new sound as the qualities are measured on.
constexpr double kProbeSeconds = 30.0;

// Wwise's default seek table step, in frames.
constexpr std::uint32_t kWwiseSeekGranularity = 16384;

// Wwise's residue codebook IDs for mono with 256/2048 blocks. Some books
// have identical contents at both qualities but use different IDs.
constexpr std::array<std::uint16_t, 12> kMonoQ0ResidueBooks = {176, 166, 167, 168, 169, 170,
                                                               171, 172, 173, 174, 175, 165};
constexpr std::array<std::uint16_t, 12> kMonoQ1ResidueBooks = {188, 178, 179, 180, 181, 182,
                                                               183, 184, 185, 186, 187, 177};

std::uint8_t block_exponent(long size) {
    return static_cast<std::uint8_t>(bit_length(static_cast<std::uint32_t>(size)) - 1);
}

std::span<const std::uint16_t> residue_books_for(int channels, long small_block, long large_block, int quality) {
    if (channels == 1 && small_block == 256 && large_block == 2048 && quality <= 1) {
        return quality == 0 ? std::span<const std::uint16_t>(kMonoQ0ResidueBooks)
                            : std::span<const std::uint16_t>(kMonoQ1ResidueBooks);
    }
    return {};
}

// The setup of aoTuV at that quality, if it's the original's.
std::optional<WemSetup> setup_at(const WemVorbisFormat& format, const VorbisEncoder& encoder) {
    if (block_exponent(encoder.block_size(0)) != format.small_block ||
        block_exponent(encoder.block_size(1)) != format.large_block) {
        return std::nullopt;
    }
    try {
        auto setup = to_wem_setup_like(encoder.setup_packet(), format.channels, format.setup);
        if (setup.bytes == format.setup) {
            return setup;
        }
    } catch (const std::runtime_error&) {
        return std::nullopt;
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
                                         const Pcm& pcm, std::span<const std::uint8_t> akd = {}) {
    std::vector<WemVorbisPacket> packets;
    for (const auto& packet : encoder.encode(pcm)) {
        packets.push_back(to_wem_packet(packet, setup));
    }
    return write_wem_vorbis(format, packets, static_cast<std::uint32_t>(pcm.frames()),
                            loop_within(pcm.loop, pcm.frames()), pcm.markers, akd);
}

// A quality that gives a compatible setup.
struct Candidate {
    float quality = 0;
    bool coupling = true;
    WemSetup setup;
    WemVorbisFormat format;
};

// The qualities of Wwise (0..10, aoTuV's / 10) that give the original's setup.
std::vector<Candidate> setup_candidates(const WemVorbisFormat& format, bool coupling = true) {
    std::vector<Candidate> candidates;
    for (int step = kMinWemQuality; step <= kMaxWemQuality; ++step) {
        const float quality = static_cast<float>(step) / 10.0f;
        try {
            VorbisEncoder encoder(format.channels, format.sample_rate, quality, coupling);
            if (auto setup = setup_at(format, encoder)) {
                candidates.push_back({quality, coupling, std::move(*setup), format});
            }
        } catch (const std::runtime_error&) {
            continue;
        }
    }
    return candidates;
}

std::vector<Candidate> fallback_candidates(const WemVorbisFormat& original_format) {
    // Wwise's aoTuV 6.03 codebook library only has coupled books for stereo.
    const bool coupling = original_format.channels == 2;
    std::vector<Candidate> candidates;
    for (int step = kMinWemQuality; step <= kMaxWemQuality; ++step) {
        const float quality = static_cast<float>(step) / 10.0f;
        try {
            VorbisEncoder encoder(original_format.channels, original_format.sample_rate, quality, coupling);
            const long small_block = encoder.block_size(0);
            const long large_block = encoder.block_size(1);
            const auto residue_books = residue_books_for(original_format.channels, small_block, large_block, step);
            WemSetup setup = to_wem_setup(encoder.setup_packet(), original_format.channels, residue_books);
            const WemDecoderMemory memory = wem_decoder_memory(encoder.setup_packet(), original_format.channels);

            WemVorbisFormat format;
            format.channels = original_format.channels;
            format.sample_rate = original_format.sample_rate;
            format.channel_config = original_format.channel_config;
            format.setup = setup.bytes;
            format.small_block = block_exponent(small_block);
            format.large_block = block_exponent(large_block);
            format.decode_alloc = memory.x86;
            format.decode_alloc_x64 = memory.x64;
            format.setup_hash = setup_hash(setup.bytes);
            format.seek_granularity = original_format.seek_granularity;
            candidates.push_back({quality, coupling, std::move(setup), std::move(format)});
        } catch (const std::runtime_error&) {
            continue;
        }
    }
    return candidates;
}

// Stored packets and the frames they decode to.
struct PacketSpan {
    std::size_t bytes = 0;  // with the size of each
    std::int64_t frames = 0;
};

// Each packet after the first decodes a quarter of its block and of the
// block before.
PacketSpan measure(std::span<const std::span<const std::uint8_t>> packets, const WemVorbisFormat& format,
                   const WemSetup& setup) {
    PacketSpan span;
    long previous = 0;
    for (const auto packet : packets) {
        BitReader in(packet);
        const auto mode = in.get(setup.mode_bits);
        if (mode >= setup.long_modes.size()) {
            throw std::runtime_error("a packet of the .wem has an unknown mode");
        }
        const long block = 1L << (setup.long_modes[mode] ? format.large_block : format.small_block);
        if (previous != 0) {
            span.frames += previous / 4 + block / 4;
        }
        previous = block;
        span.bytes += 2 + packet.size();
    }
    return span;
}

double bytes_per_frame(const PacketSpan& span) {
    if (span.frames <= 0) {
        throw std::runtime_error("no sound to measure");
    }
    return static_cast<double>(span.bytes) / static_cast<double>(span.frames);
}

// The start of the sound, up to `frames`.
Pcm sound_start(const Pcm& pcm, std::int64_t frames) {
    if (pcm.frames() <= static_cast<std::size_t>(frames)) {
        return pcm;
    }
    const auto samples = static_cast<std::ptrdiff_t>(frames) * pcm.channels;
    return {pcm.channels, pcm.sample_rate, {pcm.samples.begin(), pcm.samples.begin() + samples}};
}

PacketSpan encoded_span(const Candidate& candidate, const Pcm& pcm) {
    VorbisEncoder encoder(candidate.format.channels, candidate.format.sample_rate, candidate.quality,
                          candidate.coupling);
    std::vector<WemVorbisPacket> packets;
    for (const auto& packet : encoder.encode(pcm)) {
        packets.push_back(to_wem_packet(packet, candidate.setup));
    }
    std::vector<std::span<const std::uint8_t>> bytes;
    for (const auto& packet : packets) {
        bytes.emplace_back(packet.bytes);
    }
    return measure(bytes, candidate.format, candidate.setup);
}

const Candidate& nearest_usual_quality(std::span<const Candidate> candidates) {
    return *std::ranges::min_element(
        candidates, {}, [](const Candidate& candidate) { return std::abs(candidate.quality - kUsualQuality); });
}

const Candidate& nearest_bitrate_candidate(std::span<const Candidate> candidates, double target_bytes_per_frame,
                                           int sample_rate, const Pcm& pcm) {
    const Pcm probe = sound_start(pcm, static_cast<std::int64_t>(kProbeSeconds * sample_rate));
    const Candidate* best = &candidates.front();
    double best_distance = std::numeric_limits<double>::max();
    for (const auto& candidate : candidates) {
        const double distance =
            std::abs(std::log(bytes_per_frame(encoded_span(candidate, probe)) / target_bytes_per_frame));
        if (distance < best_distance) {
            best = &candidate;
            best_distance = distance;
        }
    }
    return *best;
}

// The new sound (its start) encoded at each quality: the one nearest to the
// original in bytes per frame. Throws std::runtime_error if the original
// has no whole packet (a short prefetched start).
const Candidate& matching_quality(std::span<const std::uint8_t> original_wem, const WemVorbisFormat& format,
                                  std::span<const Candidate> candidates, const Pcm& pcm) {
    const double target =
        bytes_per_frame(measure(read_wem_vorbis_packets(original_wem), format, candidates.front().setup));
    return nearest_bitrate_candidate(candidates, target, format.sample_rate, pcm);
}

// Up to 24 kHz Wwise gives several qualities one setup (5 to 10 and others).
// The original's own can't be measured on its sound (docs/wem-encoding.md):
// the new sound gets the one that keeps the original's bytes per second.
const Candidate& chosen_quality(std::span<const std::uint8_t> original_wem, const WemVorbisFormat& format,
                                std::span<const Candidate> candidates, const Pcm& pcm) {
    if (candidates.size() == 1 || pcm.frames() == 0) {
        return candidates.front();
    }
    try {
        return matching_quality(original_wem, format, candidates, pcm);
    } catch (const std::runtime_error&) {
        // A start without a whole packet: the usual quality, or the nearest.
        return nearest_usual_quality(candidates);
    }
}

const Candidate& chosen_fallback_quality(std::span<const std::uint8_t> original_wem, const WemVorbisFormat& format,
                                         std::span<const Candidate> candidates, const Pcm& pcm) {
    if (candidates.size() == 1 || pcm.frames() == 0) {
        return candidates.front();
    }
    const std::uint32_t bytes_per_second = u32_at(wem_fmt(original_wem), 0x08);
    if (bytes_per_second == 0) {
        return nearest_usual_quality(candidates);
    }
    try {
        const double target = static_cast<double>(bytes_per_second) / static_cast<double>(format.sample_rate);
        return nearest_bitrate_candidate(candidates, target, format.sample_rate, pcm);
    } catch (const std::runtime_error&) {
        return nearest_usual_quality(candidates);
    }
}

std::vector<std::uint8_t> encode_vorbis_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    const WemVorbisFormat format = read_wem_vorbis_format(original_wem);
    check_length(pcm);
    auto candidates = setup_candidates(format);
    if (candidates.empty() && format.channels > 1) {
        // aoTuV defaults to coupled templates for stereo/5.1. Wwise can use the uncoupled template.
        candidates = setup_candidates(format, false);
    }
    bool exact_setup = !candidates.empty();
    if (!exact_setup) {
        candidates = fallback_candidates(format);
    }
    if (candidates.empty()) {
        throw std::runtime_error("aoTuV doesn't encode this Vorbis format");
    }
    const Candidate& chosen = exact_setup ? chosen_quality(original_wem, format, candidates, pcm)
                                          : chosen_fallback_quality(original_wem, format, candidates, pcm);
    VorbisEncoder encoder(chosen.format.channels, chosen.format.sample_rate, chosen.quality, chosen.coupling);
    const auto akd = akd_chunk_for(original_wem, pcm);
    return encode_packets(chosen.format, encoder, chosen.setup, pcm, akd);
}

}  // namespace

std::vector<std::uint8_t> encode_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    const WemTarget target = replacement_target(original_wem);
    if (pcm.channels != target.channels || pcm.sample_rate != target.sample_rate) {
        throw std::invalid_argument("the sound must have the channels and the sample rate of the original");
    }
    switch (target.codec) {
        case WemCodec::Vorbis: return encode_vorbis_like(original_wem, pcm);
        case WemCodec::Opus: return encode_opus_like(original_wem, pcm);
        case WemCodec::PtAdpcm:
        case WemCodec::ImaAdpcm: return encode_adpcm_like(original_wem, pcm);
        case WemCodec::Pcm: break;
    }
    return encode_pcm_like(original_wem, pcm);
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
    const WemDecoderMemory memory = wem_decoder_memory(encoder.setup_packet(), pcm.channels);
    const auto residue_books = residue_books_for(pcm.channels, small_block, large_block, quality);
    const WemSetup setup = to_wem_setup(encoder.setup_packet(), pcm.channels, residue_books);

    WemVorbisFormat format;
    format.channels = pcm.channels;
    format.sample_rate = pcm.sample_rate;
    format.channel_config = wem_channel_config({}, pcm.channels);
    format.setup = setup.bytes;
    format.small_block = block_exponent(small_block);
    format.large_block = block_exponent(large_block);
    format.decode_alloc = memory.x86;
    format.decode_alloc_x64 = memory.x64;
    format.setup_hash = setup_hash(setup.bytes);
    format.seek_granularity = kWwiseSeekGranularity;
    return encode_packets(format, encoder, setup, pcm);
}

std::vector<std::uint8_t> convert_like(std::span<const std::uint8_t> original_wem, std::vector<std::uint8_t> sound,
                                       const std::string& name) {
    const WemTarget target = replacement_target(original_wem);
    Pcm pcm = with_format(decode_sound(std::move(sound), name), target.channels, target.sample_rate);
    if (pcm.markers.empty()) {
        // The original's at the same rate: the game may wait for them.
        pcm.markers = read_riff_markers(original_wem);
    }
    return encode_like(original_wem, pcm);
}

}  // namespace wq::audio
