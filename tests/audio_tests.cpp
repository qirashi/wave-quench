#include "audio/adpcm_encoder.h"
#include "audio/bits.h"
#include "audio/convolution_ir.h"
#include "audio/decoder.h"
#include "audio/flac_encoder.h"
#include "audio/live_mix.h"
#include "audio/md5.h"
#include "audio/media_export.h"
#include "audio/mp3_encoder.h"
#include "audio/ogg_vorbis.h"
#include "audio/pcm.h"
#include "audio/player.h"
#include "audio/riff.h"
#include "audio/riff_loop.h"
#include "audio/riff_markers.h"
#include "audio/vorbis_encoder.h"
#include "audio/wav_file.h"
#include "audio/wem_analysis.h"
#include "audio/wem_chunks.h"
#include "audio/wem_decoder_memory.h"
#include "audio/wem_encoder.h"
#include "audio/wem_opus.h"
#include "audio/wem_pcm.h"
#include "audio/wem_setup.h"
#include "audio/wem_vorbis.h"
#include "core/files.h"
#include "core/media_names.h"
#include "core/parallel.h"

#include <wwiser/names.h>
#include <wwiser/parser.h>

#include "../external/wwiserlib/tests/bank_builder.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <limits>
#include <numbers>
#include <numeric>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>

using namespace wq::audio;

namespace {

constexpr unsigned kBlock = 32;
constexpr unsigned kFft = 2 * kBlock;

void put(std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value, unsigned width) {
    for (unsigned i = 0; i < width; ++i) {
        bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

unsigned storage_width(unsigned type) {
    return type == 1 || type == 2 ? 2 : 4;
}

std::size_t payload_offset(unsigned type, std::size_t partitions) {
    return type == 1 ? ((128 + 4 * partitions + 127) / 128) * 128 : ((48 + 2 * partitions + 15) / 16) * 16;
}

std::vector<std::uint8_t> ir_header(unsigned type, std::uint32_t config, unsigned generated,
                                    std::span<const unsigned> bins) {
    const unsigned total = std::accumulate(bins.begin(), bins.end(), 0u);
    std::vector<std::uint8_t> media(payload_offset(type, bins.size()) +
                                    2 * storage_width(type) * (config & 255) * total);
    put(media, 0, kBlock, 2);
    put(media, 2, type, 2);
    put(media, 4, kFft, 4);
    put(media, 8, 48000, 4);
    put(media, 12, config, 4);
    put(media, 16, generated, 4);
    put(media, 28, static_cast<std::uint32_t>(bins.size()), 4);
    put(media, 32, std::max(total, 2u), 4);
    put(media, 36, std::max(*std::ranges::max_element(bins), type == 1 ? 32u : 2u), 2);
    for (std::size_t i = 0; i < bins.size(); ++i) {
        if (type == 1) {
            put(media, 128 + 4 * i, 4 * bins[i], 2);
            put(media, 130 + 4 * i, 4 * bins[i], 2);
        } else {
            put(media, 48 + 2 * i, bins[i], 2);
        }
    }
    return media;
}

std::uint32_t encode(float value, unsigned type) {
    const auto bits = std::bit_cast<std::uint32_t>(value);
    if (type == 2) {
        return bits >> 16;
    }
    if (type != 1) {
        return bits;
    }
    const auto sign = (bits >> 16) & 0x8000;
    const auto magnitude = std::abs(value);
    if (magnitude < 0x1p-14f) {
        return sign | static_cast<unsigned>(std::nearbyint(std::ldexp(magnitude, 24)));
    }
    int exponent = 0;
    const auto significand = std::frexp(magnitude, &exponent);
    return sign |
           (static_cast<unsigned>(exponent + 13) << 10) + static_cast<unsigned>(std::nearbyint(significand * 2048));
}

std::vector<std::uint8_t> make_ir(unsigned type, std::uint32_t config,
                                  const std::vector<std::vector<float>>& wwise_channels) {
    const bool overlap_save = type == 0 || type == 3;
    const auto data_blocks = wwise_channels.front().size() / kBlock;
    const auto unpadded = data_blocks + overlap_save;
    const auto partitions = type == 3 ? std::max(unpadded, std::size_t{10}) : unpadded;
    const std::vector<unsigned> bins(partitions, kBlock);
    auto media = ir_header(type, config, static_cast<unsigned>(partitions), bins);
    const auto width = storage_width(type);
    auto offset = payload_offset(type, partitions);
    // Evaluate the forward DFT directly from time samples, independently of the decoder's FFT.
    for (const auto& channel : wwise_channels) {
        for (std::size_t block = 0; block < partitions; ++block) {
            for (unsigned bin = 0; bin < kBlock; ++bin) {
                std::complex<double> coefficient{};
                for (unsigned frame = 0; frame < kFft; ++frame) {
                    const auto source =
                        static_cast<std::ptrdiff_t>(block * kBlock + frame) - (overlap_save ? kBlock : 0);
                    if (source < 0 || static_cast<std::size_t>(source) >= channel.size() ||
                        (!overlap_save && frame >= kBlock)) {
                        continue;
                    }
                    const auto angle = -2 * std::numbers::pi * bin * frame / kFft;
                    coefficient += static_cast<double>(channel[source]) * std::polar(1.0, angle);
                }
                put(media, offset, encode(static_cast<float>(coefficient.real()), type), width);
                put(media, offset + width, encode(static_cast<float>(coefficient.imag()), type), width);
                offset += 2 * width;
            }
        }
    }
    REQUIRE(offset == media.size());
    return media;
}

}  // namespace

TEST_CASE("PCM resampling retains layout and timing and channel conversion resets layout") {
    Pcm pcm{3, 48000, std::vector<float>(480 * 3, 0.25f)};
    pcm.channel_mask = 0xb;
    pcm.loop = PcmLoop{48, 240};
    pcm.markers.push_back({96, 1, "cue"});
    const auto down = resampled(pcm, 24000);
    REQUIRE(down.frames() == 240);
    CHECK(down.channel_mask == 0xb);
    CHECK(down.samples[1] == 0.25f);
    REQUIRE(down.loop);
    CHECK(down.loop->start == 24);
    CHECK(down.loop->end == 120);
    REQUIRE(down.markers.size() == 1);
    CHECK(down.markers[0].frame == 48);

    const auto stereo = with_channels(down, 2);
    CHECK_FALSE(stereo.channel_mask);
    CHECK(stereo.frames() == 240);
    CHECK(stereo.samples[1] == 0.25f);
}

TEST_CASE("Convolution reconstructs gain and phase across partitions for all four types") {
    std::vector<std::vector<float>> source(2, std::vector<float>(2 * kBlock));
    for (unsigned c = 0; c < source.size(); ++c) {
        for (const auto i : {2u + 4 * c, kBlock - 2, kBlock + 2 + 4 * c}) {
            source[c][i] = source[c][i + 1] = i == kBlock - 2 ? -0.5f : 0.25f;
        }
        // A quadrature component wholly within the second block, with zero Nyquist.
        for (unsigned i = kBlock; i < 2 * kBlock; ++i) {
            source[c][i] += static_cast<float>(0.0625 * std::sin(2 * std::numbers::pi * (i + c) / 8));
        }
    }
    for (const unsigned type : {0, 1, 2, 3}) {
        CAPTURE(type);
        const auto pcm = decode_convolution_ir(make_ir(type, 0x3102, source));
        REQUIRE(pcm);
        REQUIRE(pcm->convolution);
        CHECK(pcm->convolution->block_size == kBlock);
        CHECK(pcm->convolution->media_type == type);
        REQUIRE(pcm->frames() == (type == 3 ? 10 : 2) * kBlock);
        for (std::size_t i = 0; i < pcm->frames(); ++i) {
            for (std::size_t c = 0; c < source.size(); ++c) {
                const auto expected = i < source[c].size() ? source[c][i] : 0.0f;
                CHECK(pcm->samples[2 * i + c] == Catch::Approx(expected).margin(type == 2 ? 0.003 : 0.0004));
            }
        }
    }
}

TEST_CASE("Convolution silence and spectral pruning retain the stored timeline") {
    const std::vector<unsigned> zeroes(12, 0);
    for (const unsigned type : {0, 1, 2, 3}) {
        CAPTURE(type);
        const auto pcm = decode_convolution_ir(ir_header(type, 0x4101, 12, zeroes));
        REQUIRE(pcm);
        REQUIRE(pcm->frames() == (type == 0 ? 11 : 12) * kBlock);
        CHECK(std::ranges::all_of(pcm->samples, [](float value) { return value == 0; }));
    }
    const unsigned bins[] = {2, 0, 4};
    auto media = ir_header(0, 0x4101, 5, bins);
    put(media, payload_offset(0, 3), std::bit_cast<std::uint32_t>(1.0f), 4);
    const auto pcm = decode_convolution_ir(media);
    REQUIRE(pcm);
    REQUIRE(pcm->frames() == 3 * kBlock);
    CHECK(pcm->samples[0] == Catch::Approx(1.0 / kFft));
    CHECK(pcm->samples[kBlock] == 0);

    std::vector<unsigned> hardware_bins(10, 0);
    hardware_bins.front() = 2;
    const auto padded = decode_convolution_ir(ir_header(3, 0x4101, 15, hardware_bins));
    REQUIRE(padded);
    CHECK(padded->frames() == 10 * kBlock);
}

TEST_CASE("Convolution reconstructs a spectrum with the Nyquist bin missing") {
    std::vector<std::vector<float>> source(1, std::vector<float>(kBlock));
    source[0][7] = -0.5f;
    const auto pcm = decode_convolution_ir(make_ir(0, 0x4101, source));
    REQUIRE(pcm);
    for (unsigned i = 0; i < kBlock; ++i) {
        const double nyquist = (i % 2 == 0 ? 0.5 : -0.5) / kFft;
        CHECK(pcm->samples[i] == Catch::Approx(source[0][i] - nyquist).margin(1e-7));
    }
}

TEST_CASE("Convolution accepts a partition shorter than half its FFT") {
    const unsigned bins[] = {32};
    auto media = ir_header(2, 0x4101, 1, bins);
    put(media, 0, 20, 2);
    put(media, payload_offset(2, 1), encode(16.0f, 2), 2);
    const auto pcm = decode_convolution_ir(media);
    REQUIRE(pcm);
    REQUIRE(pcm->frames() == 20);
    CHECK(pcm->samples.back() == 0.25f);
}

TEST_CASE("Convolution rejects damaged tables and impossible dimensions") {
    const unsigned bins[] = {32};
    const auto valid = ir_header(1, 0x4101, 1, bins);
    for (std::size_t n = 0; n < valid.size(); ++n) {
        CHECK_FALSE(decode_convolution_ir(std::span(valid).first(n)));
    }
    REQUIRE(decode_convolution_ir(valid));
    const auto corrupt = [&](unsigned offset, std::uint32_t value, unsigned width) {
        auto media = valid;
        put(media, offset, value, width);
        return decode_convolution_ir(media);
    };
    CHECK_FALSE(corrupt(0, 0, 2));
    CHECK_FALSE(corrupt(2, 4, 2));
    CHECK_FALSE(corrupt(4, 0xffffffff, 4));
    CHECK_FALSE(corrupt(8, 0, 4));
    CHECK_FALSE(corrupt(12, 0x2204, 4));
    CHECK_FALSE(corrupt(12, 0x4102, 4));
    CHECK_FALSE(corrupt(28, 0xffffffff, 4));
    CHECK_FALSE(corrupt(32, 0xffffffff, 4));
    CHECK_FALSE(corrupt(36, 16, 2));
    CHECK_FALSE(corrupt(130, 32, 2));
    CHECK_FALSE(corrupt(256, 0x7e00, 2));
    CHECK_FALSE(corrupt(258, 0xfc00, 2));
    const auto subnormal = corrupt(256, 1, 2);
    REQUIRE(subnormal);
    CHECK(subnormal->samples.front() == 0x1p-30f);
    auto too_large = ir_header(2, 255, 18000, std::vector<unsigned>(18000, 0));
    CHECK_FALSE(decode_convolution_ir(too_large));

    for (const unsigned type : {0, 2, 3}) {
        auto media = ir_header(type, 0x4101, 1, bins);
        auto tail = media;
        tail.push_back(0);
        CHECK_FALSE(decode_convolution_ir(tail));
        const auto width = storage_width(type);
        const auto infinity = std::bit_cast<std::uint32_t>(std::numeric_limits<float>::infinity());
        put(media, payload_offset(type, 1), width == 2 ? infinity >> 16 : infinity, width);
        CHECK_FALSE(decode_convolution_ir(media));
    }
}

TEST_CASE("Multichannel convolution puts LFE in WAV order and preserves explicit masks") {
    struct Layout {
        unsigned channels;
        unsigned mask;
    };
    const Layout layouts[] = {{1, 4},     {2, 3},     {3, 0xb},  {4, 0x33}, {5, 0x607},
                              {6, 0x60f}, {8, 0x63f}, {6, 0x3f}, {4, 0},    {1, 8}};
    for (const auto [channels, mask] : layouts) {
        CAPTURE(channels, mask);
        std::vector<std::vector<float>> source(channels, std::vector<float>(kBlock));
        for (unsigned c = 0; c < channels; ++c) {
            source[c][2 * c] = source[c][2 * c + 1] = 0.0625f * (c + 1);
        }
        const auto config = (mask << 12) | (mask == 0 ? 0 : 0x100) | channels;
        const auto pcm = decode_convolution_ir(make_ir(2, config, source));
        REQUIRE(pcm);
        CHECK(pcm->channel_mask == mask);
        const auto wav = wav_file(*pcm, WavSample::Float32);
        const auto fmt = riff_chunk(wav, "fmt ");
        REQUIRE(fmt);
        REQUIRE(fmt->size() == 40);
        CHECK(u16_at(*fmt, 0) == 0xfffe);
        CHECK(u32_at(*fmt, 20) == mask);
        const auto reread = decode_sound(wav, "ir.wav");
        REQUIRE(reread.channels == channels);
        REQUIRE(reread.frames() == kBlock);
        CHECK(reread.channel_mask == mask);
        for (unsigned c = 0; c < channels; ++c) {
            const auto lfe = static_cast<unsigned>(std::popcount(mask & 7));
            const auto wwise = (mask & 8) == 0 ? c : c == lfe ? channels - 1 : c > lfe ? c - 1 : c;
            for (unsigned i = 0; i < kBlock; ++i) {
                CHECK(reread.samples[i * channels + c] == Catch::Approx(source[wwise][i]).margin(0.003));
            }
        }
    }
}

TEST_CASE("Ambisonic convolution round-trips FuMa WAV with order and normalization") {
    for (const unsigned channels : {1, 4, 9, 16}) {
        CAPTURE(channels);
        std::vector<std::vector<float>> source(channels, std::vector<float>(kBlock));
        for (unsigned c = 0; c < channels; ++c) {
            source[c][2 * c] = source[c][2 * c + 1] = 0.03125f * (c + 1);
        }
        const auto pcm = decode_convolution_ir(make_ir(2, 0x200 | channels, source));
        REQUIRE(pcm);
        CHECK(pcm->ambisonic);
        CHECK_FALSE(pcm->channel_mask);
        CHECK(resampled(*pcm, 24000).ambisonic);
        const auto order_zero = with_channels(*pcm, 1);
        REQUIRE(order_zero.ambisonic);
        CHECK(order_zero.samples.front() == pcm->samples.front());
        CHECK_THROWS(with_channels(*pcm, 2));
        const auto wav = wav_file(*pcm, WavSample::Float32);
        const auto fmt = riff_chunk(wav, "fmt ");
        REQUIRE(fmt);
        REQUIRE(fmt->size() == 40);
        CHECK(u32_at(*fmt, 20) == 0);
        CHECK(u32_at(*fmt, 28) == 0x11d30721);
        const auto data = riff_chunk(wav, "data");
        REQUIRE(data);
        CHECK(std::bit_cast<float>(u32_at(*data, 0)) == Catch::Approx(pcm->samples[0] / std::sqrt(2.0f)));
        if (channels >= 4) {
            const auto x_at = 6 * channels + 1;
            CHECK(std::bit_cast<float>(u32_at(*data, 4 * x_at)) == Catch::Approx(pcm->samples[x_at + 2]));
        }
        const auto reread = decode_sound(wav, "ambisonic.wav");
        REQUIRE(reread.ambisonic);
        REQUIRE(reread.channels == channels);
        REQUIRE(reread.samples.size() == pcm->samples.size());
        for (std::size_t i = 0; i < pcm->samples.size(); ++i) {
            CHECK(reread.samples[i] == Catch::Approx(pcm->samples[i]).margin(1e-6));
        }
    }
}

TEST_CASE("Ordinary PCM16 WAV retains its layout and clipping") {
    const Pcm pcm{2, 48000, {0.25f, -0.5f, 1.1f, -1.1f}};
    const auto wav = wav_file(pcm, WavSample::Pcm16);
    const auto fmt = riff_chunk(wav, "fmt ");
    REQUIRE(fmt);
    REQUIRE(fmt->size() == 16);
    CHECK(u16_at(*fmt, 0) == 1);
    const auto reread = decode_sound(wav, "stereo.wav");
    CHECK_FALSE(reread.ambisonic);
    CHECK_FALSE(reread.channel_mask);
    REQUIRE(reread.frames() == 2);
    CHECK(reread.samples[0] == Catch::Approx(0.25).margin(0.0001));
    CHECK(reread.samples[1] == Catch::Approx(-0.5).margin(0.0001));
    CHECK(reread.samples[2] == Catch::Approx(1.0).margin(0.0001));
    CHECK(reread.samples[3] == Catch::Approx(-1.0).margin(0.0001));
}

TEST_CASE("Mono WEM Vorbis Q0 and Q1 reproduce Wwise setup at 26 and 48 kHz") {
    struct Reference {
        int rate;
        int quality;
        std::uint32_t setup_hash;
        std::uint32_t alloc;
        std::uint32_t alloc_x64;
    };
    // Wwise 2023.1.4, Windows Vorbis conversion.
    constexpr Reference references[] = {
        {26000, 0, 0xb8fb1529, 17892, 18292},
        {26000, 1, 0x44ec07ad, 15492, 15892},
        {48000, 0, 0x9839088d, 17892, 18292},
        {48000, 1, 0xaca81e41, 15492, 15892},
    };
    for (const auto& reference : references) {
        CAPTURE(reference.rate, reference.quality);
        const Pcm pcm{1, reference.rate, std::vector<float>(4096)};
        const auto wem = encode_wem(pcm, reference.quality);
        const auto format = read_wem_vorbis_format(wem);
        CHECK(format.setup_hash == reference.setup_hash);
        CHECK(format.decode_alloc == reference.alloc);
        CHECK(format.decode_alloc_x64 == reference.alloc_x64);
        CHECK(format.small_block == 8);
        CHECK(format.large_block == 11);

        const auto replacement = read_wem_vorbis_format(encode_like(wem, pcm));
        CHECK(replacement.setup == format.setup);
    }
}

namespace {

std::vector<std::uint8_t> make_sine_wav(int sample_rate, std::size_t frames, float amplitude = 0.5f) {
    Pcm pcm{1, sample_rate, std::vector<float>(frames)};
    for (std::size_t i = 0; i < frames; ++i) {
        pcm.samples[i] = amplitude * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * i / sample_rate);
    }
    return wav_file(pcm, WavSample::Float32);
}

}  // namespace

TEST_CASE("LiveMix continue_from scales cursor across sample rates and fades out cut voices") {
    const auto wav_48k = std::make_shared<MixSound>("a48.wav", make_sine_wav(48000, 48000, 0.8f));
    const auto wav_24k = std::make_shared<MixSound>("a24.wav", make_sine_wav(24000, 24000, 0.8f));
    const std::vector<std::shared_ptr<MixSound>> both{wav_48k, wav_24k};
    REQUIRE(decode_sounds(both).empty());

    // Advance mix 1 past 0.5 s at 48 kHz (cursor ~24000 frames).
    MixVoice v1;
    v1.id = 42;
    v1.sound = wav_48k;
    LiveMix mix1({v1}, 2.0, std::nullopt);
    std::vector<float> buf(24000 * 2);
    REQUIRE(mix1.read(buf) == 24000);

    // Replace with 24 kHz sound of the same id, cut at 0.25 s (already past its end).
    // The previous voice must be pushed into released_ and fade out instead of dropping to zero.
    MixVoice v2;
    v2.id = 42;
    v2.sound = wav_24k;
    v2.end = 0.25;
    LiveMix mix2({v2}, 2.0, std::nullopt);
    mix2.continue_from(mix1);
    std::vector<float> fade(512 * 2);
    REQUIRE(mix2.read(fade) == 512);
    float peak = 0.0f;
    for (const float sample : fade) {
        peak = std::max(peak, std::abs(sample));
    }
    CHECK(peak > 0.05f);

    // Replace with a longer 24 kHz sound of the same id: cursor scales from 24000 (48k) to 12000 (24k),
    // so 0.5 s remains to play instead of immediately finishing at frame 24000.
    MixVoice v3;
    v3.id = 42;
    v3.sound = wav_24k;
    LiveMix mix3({v3}, 2.0, std::nullopt);
    mix3.continue_from(mix1);
    std::vector<float> cont(1024 * 2);
    REQUIRE(mix3.read(cont) == 1024);
    float cont_peak = 0.0f;
    for (const float sample : cont) {
        cont_peak = std::max(cont_peak, std::abs(sample));
    }
    CHECK(cont_peak > 0.1f);
}

TEST_CASE("LiveMix continue_from picks up voices decoded after construction") {
    const auto old_sound = std::make_shared<MixSound>("old.wav", make_sine_wav(48000, 48000, 0.5f));
    const auto late_sound = std::make_shared<MixSound>("late.wav", make_sine_wav(48000, 48000, 0.5f));
    const std::vector<std::shared_ptr<MixSound>> first{old_sound};
    REQUIRE(decode_sounds(first).empty());

    MixVoice v1;
    v1.id = 7;
    v1.sound = old_sound;
    LiveMix playing({v1}, 2.0, std::nullopt);
    std::vector<float> warmup(1024 * 2);
    REQUIRE(playing.read(warmup) == 1024);

    // Construct next mix before `late_sound` is decoded, then decode it before handoff.
    MixVoice v2;
    v2.id = 7;
    v2.sound = late_sound;
    LiveMix next({v2}, 2.0, std::nullopt);
    const std::vector<std::shared_ptr<MixSound>> second{late_sound};
    REQUIRE(decode_sounds(second).empty());

    next.continue_from(playing);
    std::vector<float> out(512 * 2);
    REQUIRE(next.read(out) == 512);
    float peak = 0.0f;
    for (const float sample : out) {
        peak = std::max(peak, std::abs(sample));
    }
    CHECK(peak > 0.05f);
}

TEST_CASE("LiveMix and integer_samples tolerate NaN and infinity") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const Pcm special{1, 48000, {nan, inf, -inf, 0.25f}};
    const auto ints = integer_samples(special, 16);
    REQUIRE(ints.size() == 4);
    CHECK(ints[0] == 0);
    CHECK(ints[1] == 32767);
    CHECK(ints[2] == -32768);
    CHECK(ints[3] > 0);

    const auto sound = std::make_shared<MixSound>("tone.wav", make_sine_wav(48000, 4800, 0.5f));
    const std::vector<std::shared_ptr<MixSound>> sounds{sound};
    REQUIRE(decode_sounds(sounds).empty());
    MixVoice voice;
    voice.sound = sound;
    voice.start = nan;
    voice.volume_db = nan;
    voice.pitch_cents = inf;
    LiveMix mix({voice}, nan, MixLoop{nan, inf});
    CHECK(mix.format().samples == 0);
}

TEST_CASE("MP3 encoder handles low sample rates and parallel calls") {
    const Pcm low_mono{1, 4000, std::vector<float>(2000, 0.1f)};
    const auto low_mp3 = mp3_file(low_mono, Mp3Settings{.bitrate = 64});
    CHECK_FALSE(low_mp3.empty());

    const Pcm stereo{2, 44100, std::vector<float>(4410 * 2, 0.1f)};
    std::vector<std::vector<std::uint8_t>> results(16);
    wq::parallel_for(results.size(),
                     [&](std::size_t i) { results[i] = mp3_file(stereo, Mp3Settings{.bitrate = 128}); });
    for (const auto& mp3 : results) {
        CHECK(mp3.size() > 100);
    }
}

namespace {

int dominant_tone(const Pcm& pcm, int channel, std::span<const int> tones) {
    const std::size_t frames = pcm.frames();
    const std::size_t channels = static_cast<std::size_t>(pcm.channels);
    int best_tone = tones.front();
    double best_power = -1.0;
    for (const int freq : tones) {
        const double k = 2.0 * std::cos(2.0 * std::numbers::pi * freq / pcm.sample_rate);
        double a = 0.0;
        double b = 0.0;
        for (std::size_t i = 0; i < frames; ++i) {
            const double next = pcm.samples[i * channels + static_cast<std::size_t>(channel)] + k * a - b;
            b = a;
            a = next;
        }
        const double power = a * a + b * b - k * a * b;
        if (power > best_power) {
            best_power = power;
            best_tone = freq;
        }
    }
    return best_tone;
}

std::vector<std::uint8_t> make_vorbis_wem(const Pcm& pcm, float quality, bool coupling,
                                          std::optional<std::uint32_t> granularity = 16384) {
    VorbisEncoder encoder(pcm.channels, pcm.sample_rate, quality, coupling);
    const WemSetup setup = to_wem_setup(encoder.setup_packet(), pcm.channels);
    WemVorbisFormat format;
    format.channels = pcm.channels;
    format.sample_rate = pcm.sample_rate;
    format.channel_config = pcm.channels == 6   ? ((0x3Fu << 12) | (1u << 8) | 6u)
                            : pcm.channels == 2 ? ((0x3u << 12) | (1u << 8) | 2u)
                                                : ((0x4u << 12) | (1u << 8) | 1u);
    format.setup = setup.bytes;
    const auto bit_exp = [](long n) {
        std::uint8_t e = 0;
        while ((1L << e) < n) {
            ++e;
        }
        return e;
    };
    format.small_block = bit_exp(encoder.block_size(0));
    format.large_block = bit_exp(encoder.block_size(1));
    format.setup_hash = setup_hash(setup.bytes);
    format.seek_granularity = granularity;
    std::vector<WemVorbisPacket> wem_packets;
    for (const auto& packet : encoder.encode(pcm)) {
        BitReader in(packet.bytes);
        REQUIRE(in.get(1) == 0);
        const auto mode = in.get(setup.mode_bits);
        const bool is_long = setup.long_modes.at(mode);
        if (is_long) {
            in.get(2);
        }
        BitWriter out;
        out.put(setup.mode_bits, mode);
        while (in.position() < in.size()) {
            const auto bits = static_cast<int>(std::min<std::size_t>(32, in.size() - in.position()));
            out.put(bits, in.get(bits));
        }
        wem_packets.push_back({out.take(), is_long});
    }
    return write_wem_vorbis(format, wem_packets, static_cast<std::uint32_t>(pcm.frames()), pcm.loop, pcm.markers);
}

std::vector<std::uint8_t> make_pcm_extensible_wem(int channels, int sample_rate, std::uint16_t bits, bool is_float) {
    const auto block_align = static_cast<std::uint32_t>(channels * bits / 8);
    std::vector<std::uint8_t> fmt;
    ByteWriter out(fmt);
    out.u16(0xFFFE);
    out.u16(static_cast<std::uint32_t>(channels));
    out.u32(static_cast<std::uint32_t>(sample_rate));
    out.u32(static_cast<std::uint32_t>(sample_rate) * block_align);
    out.u16(block_align);
    out.u16(bits);
    out.u16(22);    // cbSize
    out.u16(bits);  // wValidBitsPerSample
    out.u32(channels == 1 ? 0x4u : 0x3u);
    const std::uint16_t subformat = is_float ? 3u : 1u;
    out.u16(subformat);
    for (const std::uint8_t b : {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}) {
        out.u8(b);
    }
    return riff_wave(chunk_bytes("fmt ", fmt), std::vector<std::uint8_t>(block_align * 64, 0));
}

}  // namespace

TEST_CASE("Ogg Vorbis 5.1 and uncoupled WEM Vorbis 5.1 preserve channel order through Decoder") {
    constexpr int tones[6] = {331, 443, 557, 71, 661, 773};
    Pcm pcm{6, 48000, std::vector<float>(24000 * 6)};
    for (std::size_t i = 0; i < 24000; ++i) {
        for (int c = 0; c < 6; ++c) {
            pcm.samples[i * 6 + c] = 0.25f * std::sin(2.0f * std::numbers::pi_v<float> * tones[c] * i / 48000.0f);
        }
    }

    // Standard Ogg Vorbis 5.1 uses Xiph channel order; Decoder remaps back to WAV order.
    const auto ogg = ogg_vorbis_file(pcm, 7.0f);
    const auto decoded_ogg = decode_sound(ogg, "surround.ogg");
    REQUIRE(decoded_ogg.channels == 6);
    for (int c = 0; c < 6; ++c) {
        CAPTURE(c);
        CHECK(dominant_tone(decoded_ogg, c, tones) == tones[c]);
    }

    // WEM Vorbis 5.1 (uncoupled) keeps WAV channel order; encode_like hits uncoupled fallback.
    const auto orig_wem = make_vorbis_wem(pcm, 0.7f, false);
    const auto replaced = encode_like(orig_wem, pcm);
    const auto decoded_wem = decode_sound(replaced, "surround.wem");
    REQUIRE(decoded_wem.channels == 6);
    for (int c = 0; c < 6; ++c) {
        CAPTURE(c);
        CHECK(dominant_tone(decoded_wem, c, tones) == tones[c]);
    }
}

TEST_CASE("Uncoupled stereo Vorbis WEM replacement succeeds via encode_like fallback") {
    Pcm pcm{2, 48000, std::vector<float>(8192 * 2)};
    for (std::size_t i = 0; i < 8192; ++i) {
        pcm.samples[i * 2] = 0.25f * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * i / 48000.0f);
        pcm.samples[i * 2 + 1] = 0.25f * std::sin(2.0f * std::numbers::pi_v<float> * 880.0f * i / 48000.0f);
    }
    const auto orig = make_vorbis_wem(pcm, 0.7f, false);
    const auto replaced = encode_like(orig, pcm);
    const auto decoded = decode_sound(replaced, "stereo_uncoupled.wem");
    CHECK(decoded.channels == 2);
    CHECK(decoded.frames() == pcm.frames());
}

TEST_CASE("High-bitrate 5.1 Vorbis WEM seek table handles >65535-byte steps and seeks cleanly") {
    // Construct synthetic long-block packets of 12000 bytes each so a 16384-frame step exceeds 65535 bytes.
    WemVorbisFormat format;
    format.channels = 6;
    format.sample_rate = 48000;
    format.small_block = 8;
    format.large_block = 11;
    format.seek_granularity = 16384;
    format.setup = {0x01, 0x02};
    format.setup_hash = setup_hash(format.setup);
    std::vector<WemVorbisPacket> packets(80, {std::vector<std::uint8_t>(12000, 0xAB), true});
    const std::uint32_t frames = 60000;
    CHECK_NOTHROW(write_wem_vorbis(format, packets, frames));
}

TEST_CASE("Opus, PTADPCM, IMA ADPCM, and 0xFFFE PCM WEMs replace and round-trip through Decoder") {
    Pcm mono{1, 48000, std::vector<float>(4800)};
    for (std::size_t i = 0; i < mono.frames(); ++i) {
        mono.samples[i] = 0.3f * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * i / 48000.0f);
    }
    mono.loop = PcmLoop{480, 2400};
    mono.markers.push_back({960, 1, "mark"});

    // Opus 0x3040 template.
    std::vector<std::uint8_t> opus_fmt;
    {
        ByteWriter out(opus_fmt);
        out.u16(0x3040);
        out.u16(1);
        out.u32(48000);
        out.u32(6000);
        out.u16(0);
        out.u16(0);
        out.u16(16);
        out.u16(0);
        out.u32((0x4u << 12) | (1u << 8) | 1u);
        out.u32(4800);
        out.u32(0);
        out.u32(4800);
    }
    const auto opus_orig = riff_wave(chunk_bytes("fmt ", opus_fmt), std::vector<std::uint8_t>(64, 0));
    const auto opus_wem = encode_opus_like(opus_orig, mono);
    const auto opus_dec = decode_sound(opus_wem, "test.wem");
    CHECK(opus_dec.channels == 1);
    CHECK(opus_dec.frames() == mono.frames());
    REQUIRE(opus_dec.loop.has_value());
    CHECK(opus_dec.loop->start == 480);
    CHECK(opus_dec.loop->end == 2400);
    REQUIRE(opus_dec.markers.size() == 1);
    CHECK(opus_dec.markers[0].frame == 960);

    // PTADPCM 0x8311.
    std::vector<std::uint8_t> pt_fmt;
    {
        ByteWriter out(pt_fmt);
        out.u16(0x8311);
        out.u16(1);
        out.u32(48000);
        out.u32(27000);
        out.u16(0x24);
        out.u16(4);
        out.u16(6);
        out.u16(0);
        out.u32((0x4u << 12) | (1u << 8) | 1u);
    }
    const auto pt_orig = riff_wave(chunk_bytes("fmt ", pt_fmt), std::vector<std::uint8_t>(0x24, 0));
    const auto pt_wem = encode_adpcm_like(pt_orig, mono);
    CHECK(decode_sound(pt_wem, "pt.wem").channels == 1);

    // IMA ADPCM 0x0002.
    std::vector<std::uint8_t> ima_fmt;
    {
        ByteWriter out(ima_fmt);
        out.u16(0x0002);
        out.u16(1);
        out.u32(48000);
        out.u32(27000);
        out.u16(0x24);
        out.u16(4);
        out.u16(6);
        out.u16(0);
        out.u32((0x4u << 12) | (1u << 8) | 1u);
    }
    const auto ima_orig = riff_wave(chunk_bytes("fmt ", ima_fmt), std::vector<std::uint8_t>(0x24, 0));
    const auto ima_wem = encode_adpcm_like(ima_orig, mono);
    CHECK(decode_sound(ima_wem, "ima.wem").channels == 1);

    // Invalid ADPCM block_align throws instead of dividing by zero.
    std::vector<std::uint8_t> bad_fmt = ima_fmt;
    bad_fmt[0x0C] = 0;
    bad_fmt[0x0D] = 0;
    const auto bad_orig = riff_wave(chunk_bytes("fmt ", bad_fmt), std::vector<std::uint8_t>(16, 0));
    CHECK_THROWS_AS(encode_adpcm_like(bad_orig, mono), std::runtime_error);

    // 40-byte 0xFFFE Float32 PCM template gets valid PCM SubFormat GUID and wValidBitsPerSample = 16.
    const auto pcm_orig = make_pcm_extensible_wem(1, 48000, 32, true);
    const auto pcm_wem = encode_pcm_like(pcm_orig, mono);
    const auto pcm_fmt_out = riff_chunk(pcm_wem, "fmt ");
    REQUIRE(pcm_fmt_out.has_value());
    REQUIRE(pcm_fmt_out->size() == 40);
    CHECK(u16_at(*pcm_fmt_out, 0x0E) == 16);
    CHECK(u16_at(*pcm_fmt_out, 0x12) == 16);
    CHECK(u16_at(*pcm_fmt_out, 0x18) == 1);  // KSDATAFORMAT_SUBTYPE_PCM
    CHECK(decode_sound(pcm_wem, "pcm.wem").frames() == mono.frames());
}

TEST_CASE("riff_wave leaves trailing odd data unpadded while chunk_bytes pads intermediate chunks") {
    const std::vector<std::uint8_t> odd_data{1, 2, 3};
    const auto chunk = chunk_bytes("junk", odd_data);
    CHECK(chunk.size() == 8 + odd_data.size() + 1);
    CHECK(chunk.back() == 0);

    const auto wav = riff_wave({}, odd_data);
    CHECK(wav.size() == 12 + 8 + odd_data.size());
    CHECK(u32_at(wav, 4) == wav.size() - 8);
    CHECK(wav.back() == 3);

    // 5.1 frame with energy only in FC (index 2) and LFE (index 3) must split equally to Left and Right.
    Pcm fc_only{6, 48000, {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f}};
    const auto stereo_fc = with_channels(fc_only, 2);
    REQUIRE(stereo_fc.frames() == 1);
    CHECK(stereo_fc.samples[0] == Catch::Approx(stereo_fc.samples[1]));
    CHECK(stereo_fc.samples[0] > 0.0f);

    Pcm lfe_only{6, 48000, {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f}};
    const auto stereo_lfe = with_channels(lfe_only, 2);
    CHECK(stereo_lfe.samples[0] == Catch::Approx(stereo_lfe.samples[1]));
    CHECK(stereo_lfe.samples[0] > 0.0f);
}

namespace {

std::string md5_hex(const std::array<std::uint8_t, 16>& digest) {
    std::string out;
    out.reserve(32);
    for (const auto byte : digest) {
        out += std::format("{:02x}", byte);
    }
    return out;
}

std::array<std::uint8_t, 16> compute_md5(std::string_view text) {
    Md5 md5;
    md5.add({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
    return md5.finish();
}

std::uint32_t u32_be(std::span<const std::uint8_t> bytes, std::size_t offset) {
    return (std::uint32_t{bytes[offset]} << 24) | (std::uint32_t{bytes[offset + 1]} << 16) |
           (std::uint32_t{bytes[offset + 2]} << 8) | std::uint32_t{bytes[offset + 3]};
}

double tone_power(std::span<const float> samples, int channels, int channel, int sample_rate, double freq,
                  std::size_t skip_frames = 2048) {
    const std::size_t frames = samples.size() / static_cast<std::size_t>(channels);
    REQUIRE(frames > skip_frames);
    const double k = 2.0 * std::cos(2.0 * std::numbers::pi * freq / sample_rate);
    double a = 0.0;
    double b = 0.0;
    for (std::size_t i = skip_frames; i < frames; ++i) {
        const double next =
            samples[i * static_cast<std::size_t>(channels) + static_cast<std::size_t>(channel)] + k * a - b;
        b = a;
        a = next;
    }
    return a * a + b * b - k * a * b;
}

std::vector<std::uint8_t> make_multitone_wav(int sample_rate, std::size_t frames, std::span<const double> freqs,
                                             float amplitude = 0.2f) {
    Pcm pcm{1, sample_rate, std::vector<float>(frames, 0.0f)};
    for (std::size_t i = 0; i < frames; ++i) {
        double sum = 0.0;
        for (const double f : freqs) {
            sum += std::sin(2.0 * std::numbers::pi * f * static_cast<double>(i) / sample_rate);
        }
        pcm.samples[i] = static_cast<float>(amplitude * sum);
    }
    return wav_file(pcm, WavSample::Float32);
}

void check_flac_round_trip(const Pcm& pcm, int bits) {
    const auto flac = flac_file(pcm, bits);
    REQUIRE(flac.size() >= 42);
    CHECK(std::string_view(reinterpret_cast<const char*>(flac.data()), 4) == "fLaC");
    CHECK(flac[4] == 0x80);
    CHECK(((std::uint32_t{flac[5]} << 16) | (std::uint32_t{flac[6]} << 8) | flac[7]) == 34);

    // STREAMINFO fields.
    const std::uint32_t expected_block = static_cast<std::uint32_t>(std::clamp<std::size_t>(pcm.frames(), 16, 4096));
    const std::uint32_t min_block = (std::uint32_t{flac[8]} << 8) | flac[9];
    const std::uint32_t max_block = (std::uint32_t{flac[10]} << 8) | flac[11];
    CHECK(min_block == expected_block);
    CHECK(max_block == expected_block);

    const std::uint32_t rate = (std::uint32_t{flac[18]} << 12) | (std::uint32_t{flac[19]} << 4) | (flac[20] >> 4);
    const int channels = ((flac[20] >> 1) & 0x7) + 1;
    const int bps = (((flac[20] & 0x1) << 4) | (flac[21] >> 4)) + 1;
    const std::uint64_t total_frames = (static_cast<std::uint64_t>(flac[21] & 0xF) << 32) | u32_be(flac, 22);
    CHECK(rate == static_cast<std::uint32_t>(pcm.sample_rate));
    CHECK(channels == pcm.channels);
    CHECK(bps == bits);
    CHECK(total_frames == pcm.frames());

    // Independent MD5 over little-endian interleaved integer samples.
    const auto ints = integer_samples(pcm, bits);
    const int width = bits / 8;
    std::vector<std::uint8_t> raw;
    raw.reserve(ints.size() * static_cast<std::size_t>(width));
    for (const auto sample : ints) {
        for (int b = 0; b < width; ++b) {
            raw.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(sample) >> (8 * b)));
        }
    }
    Md5 md5;
    md5.add(raw);
    const auto expected_md5 = md5.finish();
    std::array<std::uint8_t, 16> stored_md5{};
    std::copy_n(flac.begin() + 26, 16, stored_md5.begin());
    CHECK(stored_md5 == expected_md5);

    if (pcm.frames() == 0) {
        CHECK(flac.size() == 42);
        CHECK(((std::uint32_t{flac[12]} << 16) | (std::uint32_t{flac[13]} << 8) | flac[14]) == 0);
        return;
    }

    const auto decoded = decode_sound(flac, "test.flac");
    REQUIRE(decoded.channels == pcm.channels);
    REQUIRE(decoded.sample_rate == pcm.sample_rate);
    REQUIRE(decoded.samples.size() == ints.size());
    const double scale = static_cast<double>(1LL << (bits - 1));
    const double margin = bits == 16 ? 1e-4 : 1e-6;
    for (std::size_t i = 0; i < ints.size(); ++i) {
        const double expected = static_cast<double>(ints[i]) / scale;
        CHECK(decoded.samples[i] == Catch::Approx(expected).margin(margin));
    }
}

class StubSoundSource final : public SoundSource {
public:
    StubSoundSource(int channels, int sample_rate, std::int64_t total_frames, float left, float right,
                    bool throw_on_read = false)
        : left_(left), right_(right), throw_on_read_(throw_on_read) {
        format_.channels = channels;
        format_.sample_rate = sample_rate;
        format_.samples = total_frames;
        format_.codec = "stub";
    }

    const StreamFormat& format() const noexcept override { return format_; }

    std::size_t read(std::span<float> out) override {
        if (throw_on_read_) {
            throw std::runtime_error("stub read failure");
        }
        const auto ch = static_cast<std::size_t>(format_.channels);
        const std::size_t requested = out.size() / ch;
        const auto remaining = static_cast<std::size_t>(std::max<std::int64_t>(0, format_.samples - pos_));
        const std::size_t n = std::min(requested, remaining);
        for (std::size_t i = 0; i < n; ++i) {
            out[i * ch] = left_;
            if (ch > 1) {
                out[i * ch + 1] = right_;
            }
            for (std::size_t c = 2; c < ch; ++c) {
                out[i * ch + c] = 0.0f;
            }
        }
        pos_ += static_cast<std::int64_t>(n);
        return n;
    }

    bool done() const noexcept override { return pos_ >= format_.samples; }

    void seek(std::int64_t frame) override { pos_ = std::clamp<std::int64_t>(frame, 0, format_.samples); }

    std::int64_t position() const noexcept override { return pos_; }

    void continue_from(SoundSource& playing) override {
        continued_ = true;
        continued_from_pos_ = playing.position();
        seek(playing.position());
        if (continued_flag_) {
            continued_flag_->store(true, std::memory_order_release);
        }
    }

    void set_continued_flag(std::atomic<bool>* flag) { continued_flag_ = flag; }

private:
    StreamFormat format_;
    float left_ = 0.0f;
    float right_ = 0.0f;
    bool throw_on_read_ = false;
    std::int64_t pos_ = 0;
    bool continued_ = false;
    std::int64_t continued_from_pos_ = 0;
    std::atomic<bool>* continued_flag_ = nullptr;
};

}  // namespace

TEST_CASE("MD5 matches RFC 1321 vectors and streams identically across chunk boundaries") {
    struct Vector {
        std::string_view input;
        std::string_view expected;
    };
    constexpr Vector vectors[] = {
        {"", "d41d8cd98f00b204e9800998ecf8427e"},
        {"a", "0cc175b9c0f1b6a831c399e269772661"},
        {"abc", "900150983cd24fb0d6963f7d28e17f72"},
        {"message digest", "f96b697d7cb7938d525a2f31aaf161d0"},
        {"abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b"},
        {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f"},
        {"12345678901234567890123456789012345678901234567890123456789012345678901234567890",
         "57edf4a22be3c955ac49da2e2107b67a"},
    };
    for (const auto& [input, expected] : vectors) {
        CAPTURE(input);
        CHECK(md5_hex(compute_md5(input)) == expected);
    }

    for (const std::size_t length : {55u, 56u, 63u, 64u, 65u, 200u}) {
        CAPTURE(length);
        std::vector<std::uint8_t> data(length);
        for (std::size_t i = 0; i < length; ++i) {
            data[i] = static_cast<std::uint8_t>((i * 37 + 13) & 0xFF);
        }
        Md5 single;
        single.add(data);
        const auto expected = single.finish();

        for (const std::size_t chunk : {1u, 7u, 13u, 64u}) {
            CAPTURE(chunk);
            Md5 streamed;
            for (std::size_t offset = 0; offset < data.size(); offset += chunk) {
                streamed.add(std::span(data).subspan(offset, std::min(chunk, data.size() - offset)));
            }
            CHECK(streamed.finish() == expected);
        }
    }
}

TEST_CASE("FLAC encoder validates arguments, writes STREAMINFO MD5, and round-trips losslessly") {
    const Pcm mono{1, 48000, std::vector<float>(64, 0.25f)};
    CHECK_THROWS_AS(flac_file(mono, 8), std::invalid_argument);
    CHECK_THROWS_AS(flac_file(mono, 32), std::invalid_argument);
    CHECK_THROWS_AS(flac_file(Pcm{0, 48000, {}}, 16), std::invalid_argument);
    CHECK_THROWS_AS(flac_file(Pcm{9, 48000, std::vector<float>(9 * 64)}, 16), std::invalid_argument);
    CHECK_THROWS_AS(flac_file(Pcm{1, 0, std::vector<float>(64)}, 16), std::invalid_argument);
    CHECK_THROWS_AS(flac_file(Pcm{1, 1 << 20, std::vector<float>(64)}, 16), std::invalid_argument);

    // Empty and very short (<16 frames) streams.
    check_flac_round_trip(Pcm{1, 48000, {}}, 16);
    check_flac_round_trip(Pcm{2, 44100, {0.1f, -0.2f, 0.3f, -0.4f, 0.5f, -0.5f, 0.0f, 0.25f, -0.25f, 0.125f}}, 16);

    // Constant / silent subframes.
    check_flac_round_trip(Pcm{1, 48000, std::vector<float>(5000, 0.0f)}, 16);
    check_flac_round_trip(Pcm{1, 48000, std::vector<float>(2048, -0.375f)}, 24);

    // Multi-block (>4096 frames) smooth multi-tone signal.
    Pcm smooth{1, 48000, std::vector<float>(5000)};
    for (std::size_t i = 0; i < smooth.frames(); ++i) {
        const double t = static_cast<double>(i) / 48000.0;
        smooth.samples[i] = static_cast<float>(0.4 * std::sin(2.0 * std::numbers::pi * 440.0 * t) +
                                               0.2 * std::sin(2.0 * std::numbers::pi * 1320.0 * t));
    }
    check_flac_round_trip(smooth, 16);
    check_flac_round_trip(smooth, 24);

    // Stereo decorrelation: identical, inverted, and independent channels.
    Pcm stereo_same{2, 48000, std::vector<float>(4096 * 2)};
    Pcm stereo_inv{2, 48000, std::vector<float>(4096 * 2)};
    Pcm stereo_indep{2, 48000, std::vector<float>(4096 * 2)};
    for (std::size_t i = 0; i < 4096; ++i) {
        const float l = 0.5f * std::sin(2.0f * std::numbers::pi_v<float> * 330.0f * i / 48000.0f);
        const float r = 0.5f * std::sin(2.0f * std::numbers::pi_v<float> * 990.0f * i / 48000.0f);
        stereo_same.samples[2 * i] = l;
        stereo_same.samples[2 * i + 1] = l;
        stereo_inv.samples[2 * i] = l;
        stereo_inv.samples[2 * i + 1] = -l;
        stereo_indep.samples[2 * i] = l;
        stereo_indep.samples[2 * i + 1] = r;
    }
    check_flac_round_trip(stereo_same, 16);
    check_flac_round_trip(stereo_inv, 16);
    check_flac_round_trip(stereo_indep, 24);

    // Multichannel 5.1 and varied sample rates (preset, 8-bit kHz, 16-bit Hz).
    Pcm surround{6, 48000, std::vector<float>(512 * 6)};
    for (std::size_t i = 0; i < 512; ++i) {
        for (int c = 0; c < 6; ++c) {
            surround.samples[i * 6 + c] =
                0.2f * std::sin(2.0f * std::numbers::pi_v<float> * (200.0f + 150.0f * c) * i / 48000.0f);
        }
    }
    check_flac_round_trip(surround, 16);
    for (const int rate : {96000, 26000, 11025}) {
        CAPTURE(rate);
        Pcm varied{1, rate, std::vector<float>(256)};
        for (std::size_t i = 0; i < 256; ++i) {
            varied.samples[i] = 0.3f * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * i / rate);
        }
        check_flac_round_trip(varied, 16);
    }

    // High-entropy full-scale signal (exercises verbatim / wide Rice paths).
    Pcm noisy{1, 48000, std::vector<float>(1024)};
    std::uint32_t state = 0x12345678u;
    for (float& s : noisy.samples) {
        state = state * 1664525u + 1013904223u;
        s = static_cast<float>(static_cast<std::int32_t>(state)) / 2147483648.0f;
    }
    check_flac_round_trip(noisy, 24);
}

TEST_CASE("LiveMix applies lowpass, highpass, and all seven EQ filter types with continuity") {
    constexpr double kTones[] = {200.0, 1500.0, 8000.0};
    constexpr std::size_t kFrames = 12000;
    const auto wav = std::make_shared<MixSound>("tones.wav", make_multitone_wav(48000, kFrames, kTones, 0.25f));
    const std::vector<std::shared_ptr<MixSound>> list{wav};
    REQUIRE(decode_sounds(list).empty());

    const auto render = [&](wq::PlaybackFilters filters) {
        MixVoice voice;
        voice.id = 1;
        voice.sound = wav;
        voice.filters = std::move(filters);
        LiveMix mix({voice}, static_cast<double>(kFrames) / 48000.0, std::nullopt);
        std::vector<float> out(kFrames * 2);
        REQUIRE(mix.read(out) == kFrames);
        for (const float s : out) {
            REQUIRE(std::isfinite(s));
        }
        return out;
    };

    const auto dry = render({});
    const double dry_lo = tone_power(dry, 2, 0, 48000, 200.0);
    const double dry_mid = tone_power(dry, 2, 0, 48000, 1500.0);
    const double dry_hi = tone_power(dry, 2, 0, 48000, 8000.0);

    // Wwise LPF: 0 passes, 70 strongly attenuates 8 kHz relative to 200 Hz, 0.5 blends dry/wet.
    wq::PlaybackFilters lpf70;
    lpf70.lowpass.amount = 70.0;
    const auto out_lpf70 = render(lpf70);
    CHECK(tone_power(out_lpf70, 2, 0, 48000, 8000.0) < dry_hi * 0.05);
    CHECK(tone_power(out_lpf70, 2, 0, 48000, 200.0) > dry_lo * 0.5);

    wq::PlaybackFilters lpf_blend;
    lpf_blend.lowpass.amount = 0.5;
    const auto out_blend = render(lpf_blend);
    const double blend_hi = tone_power(out_blend, 2, 0, 48000, 8000.0);
    CHECK(blend_hi > 0.0);
    CHECK(blend_hi <= dry_hi * 1.1);

    // Time-varying LPF states curve ramps cleanly.
    wq::PlaybackFilters lpf_curve;
    lpf_curve.lowpass.states.points = {{0.0, 0.0}, {0.1, 70.0}, {0.25, 70.0}};
    const auto out_curve = render(lpf_curve);
    CHECK(tone_power(out_curve, 2, 0, 48000, 8000.0, 6000) < tone_power(dry, 2, 0, 48000, 8000.0, 6000) * 0.05);

    // Wwise HPF: 70 strongly attenuates 200 Hz relative to 8 kHz.
    wq::PlaybackFilters hpf70;
    hpf70.highpass.amount = 70.0;
    const auto out_hpf70 = render(hpf70);
    CHECK(tone_power(out_hpf70, 2, 0, 48000, 200.0) < dry_lo * 0.05);
    CHECK(tone_power(out_hpf70, 2, 0, 48000, 8000.0) > dry_hi * 0.5);

    // All 7 EqFilterType modes.
    {
        const auto out = render({{}, {}, {{wq::EqFilterType::Lowpass, 1000.0, 0.707, 0.0}}});
        CHECK(tone_power(out, 2, 0, 48000, 8000.0) < dry_hi * 0.05);
        CHECK(tone_power(out, 2, 0, 48000, 200.0) > dry_lo * 0.5);
    }
    {
        const auto out = render({{}, {}, {{wq::EqFilterType::Highpass, 2000.0, 0.707, 0.0}}});
        CHECK(tone_power(out, 2, 0, 48000, 200.0) < dry_lo * 0.05);
        CHECK(tone_power(out, 2, 0, 48000, 8000.0) > dry_hi * 0.5);
    }
    {
        const auto out = render({{}, {}, {{wq::EqFilterType::Bandpass, 1500.0, 4.0, 0.0}}});
        CHECK(tone_power(out, 2, 0, 48000, 1500.0) > tone_power(out, 2, 0, 48000, 200.0) * 5.0);
        CHECK(tone_power(out, 2, 0, 48000, 1500.0) > tone_power(out, 2, 0, 48000, 8000.0) * 5.0);
    }
    {
        const auto out = render({{}, {}, {{wq::EqFilterType::Notch, 1500.0, 4.0, 0.0}}});
        CHECK(tone_power(out, 2, 0, 48000, 1500.0) < dry_mid * 0.05);
        CHECK(tone_power(out, 2, 0, 48000, 200.0) > dry_lo * 0.5);
    }
    {
        const auto out = render({{}, {}, {{wq::EqFilterType::Peaking, 1500.0, 2.0, 12.0}}});
        CHECK(tone_power(out, 2, 0, 48000, 1500.0) > dry_mid * 4.0);
    }
    {
        const auto out = render({{}, {}, {{wq::EqFilterType::LowShelf, 1000.0, 0.707, -12.0}}});
        CHECK(tone_power(out, 2, 0, 48000, 200.0) < dry_lo * 0.25);
        CHECK(tone_power(out, 2, 0, 48000, 8000.0) > dry_hi * 0.5);
    }
    {
        const auto out = render({{}, {}, {{wq::EqFilterType::HighShelf, 3000.0, 0.707, 12.0}}});
        CHECK(tone_power(out, 2, 0, 48000, 8000.0) > dry_hi * 4.0);
        CHECK(tone_power(out, 2, 0, 48000, 200.0) > dry_lo * 0.5);
    }

    // Continuity across continue_from() with matching EQ and mismatched EQ band counts, plus deterministic seek(0).
    MixVoice v_match;
    v_match.id = 9;
    v_match.sound = wav;
    v_match.filters.lowpass.amount = 60.0;
    v_match.filters.eq.push_back({wq::EqFilterType::Peaking, 1500.0, 2.0, 6.0});
    LiveMix m1({v_match}, 0.25, std::nullopt);
    std::vector<float> buf(1024 * 2);
    REQUIRE(m1.read(buf) == 1024);

    LiveMix m2({v_match}, 0.25, std::nullopt);
    m2.continue_from(m1);
    REQUIRE(m2.read(buf) == 1024);
    for (const float s : buf) {
        CHECK(std::isfinite(s));
    }

    MixVoice v_mismatch = v_match;
    v_mismatch.filters.eq.push_back({wq::EqFilterType::Notch, 8000.0, 3.0, 0.0});
    LiveMix m3({v_mismatch}, 0.25, std::nullopt);
    m3.continue_from(m2);
    REQUIRE(m3.read(buf) == 1024);
    for (const float s : buf) {
        CHECK(std::isfinite(s));
    }

    m2.seek(0);
    std::vector<float> after_seek(512 * 2);
    REQUIRE(m2.read(after_seek) == 512);
    LiveMix fresh({v_match}, 0.25, std::nullopt);
    std::vector<float> fresh_out(512 * 2);
    REQUIRE(fresh.read(fresh_out) == 512);
    CHECK(after_seek == fresh_out);
}

TEST_CASE("MixSound background decode handles unreadable, corrupt, duplicate, cancelled, and concurrent calls") {
    const auto unreadable = MixSound::unreadable("bad.wem", "missing");
    CHECK(unreadable->pcm() == nullptr);
    const std::vector<std::shared_ptr<MixSound>> bad_list{unreadable};
    const auto bad_err1 = decode_sounds(bad_list);
    REQUIRE(bad_err1.size() == 1);
    CHECK(bad_err1[0] == "bad.wem: missing");
    CHECK(decode_sounds(bad_list).empty());

    const auto corrupt = std::make_shared<MixSound>("corrupt.wav", std::vector<std::uint8_t>{1, 2, 3, 4});
    const std::vector<std::shared_ptr<MixSound>> dup_list{corrupt, corrupt};
    const auto corrupt_err = decode_sounds(dup_list);
    REQUIRE(corrupt_err.size() == 1);
    CHECK(corrupt->pcm() == nullptr);
    CHECK(decode_sounds(dup_list).empty());

    // Cancelled stop token skips decoding; later call succeeds.
    const auto valid = std::make_shared<MixSound>("late.wav", make_sine_wav(48000, 4800, 0.5f));
    std::stop_source stop;
    stop.request_stop();
    const std::vector<std::shared_ptr<MixSound>> valid_list{valid};
    CHECK(decode_sounds(valid_list, stop.get_token()).empty());
    CHECK(valid->pcm() == nullptr);

    // LiveMix picks up a voice decoded concurrently after initial silence.
    MixVoice voice;
    voice.id = 5;
    voice.sound = valid;
    LiveMix mix({voice}, 0.1, std::nullopt);
    std::vector<float> silence(256 * 2);
    REQUIRE(mix.read(silence) == 256);
    CHECK(std::ranges::all_of(silence, [](float s) { return s == 0.0f; }));

    std::vector<std::string> err_a;
    std::vector<std::string> err_b;
    {
        std::jthread t1([&] { err_a = decode_sounds(valid_list); });
        std::jthread t2([&] { err_b = decode_sounds(valid_list); });
    }
    CHECK(err_a.empty());
    CHECK(err_b.empty());
    REQUIRE(valid->pcm() != nullptr);

    std::vector<float> audio(512 * 2);
    REQUIRE(mix.read(audio) == 512);
    float peak = 0.0f;
    for (const float s : audio) {
        peak = std::max(peak, std::abs(s));
    }
    CHECK(peak > 0.05f);
}

TEST_CASE("Player unloaded state, silent live playback, peaks, replace, and throwing sources") {
    Player player;
    CHECK_FALSE(player.loaded());
    CHECK_FALSE(player.paused());
    CHECK_FALSE(player.finished());
    CHECK(player.format() == nullptr);
    CHECK(player.position() == 0);
    const auto idle_peaks = player.take_peaks();
    CHECK(idle_peaks.left == 0.0f);
    CHECK(idle_peaks.right == 0.0f);

    player.set_volume(2.0f);
    player.set_volume(-1.0f);
    player.set_volume(0.0f);  // Keep live playback silent.
    player.set_paused(true);
    player.seek(100);
    player.stop();

    bool opened = false;
    try {
        player.play(std::make_unique<StubSoundSource>(2, 48000, 48000 * 5, 0.25f, 0.5f));
        opened = true;
    } catch (const std::runtime_error& e) {
        if (std::string_view(e.what()).starts_with("no sound device")) {
            SUCCEED("No audio output device available; skipped live Player assertions.");
            return;
        }
        throw;
    }
    REQUIRE(opened);
    CHECK(player.loaded());
    CHECK_FALSE(player.paused());
    REQUIRE(player.format() != nullptr);
    CHECK(player.format()->channels == 2);
    CHECK(player.format()->sample_rate == 48000);

    // Wait for audio callback to pull samples and record peaks.
    Player::Peaks peaks{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (std::chrono::steady_clock::now() < deadline && (player.position() == 0 || peaks.right == 0.0f)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        const auto next = player.take_peaks();
        peaks.left = std::max(peaks.left, next.left);
        peaks.right = std::max(peaks.right, next.right);
    }
    CHECK(player.position() > 0);
    CHECK(peaks.left == Catch::Approx(0.25f).margin(0.01f));
    CHECK(peaks.right == Catch::Approx(0.5f).margin(0.01f));

    player.set_paused(true);
    CHECK(player.paused());
    (void)player.take_peaks();
    const auto cleared = player.take_peaks();
    CHECK(cleared.left == 0.0f);
    CHECK(cleared.right == 0.0f);

    player.seek(24000);
    CHECK(player.position() == 24000);

    // Same-format replace invokes continue_from().
    std::atomic<bool> continued = false;
    auto replacement = std::make_unique<StubSoundSource>(2, 48000, 48000 * 5, 0.25f, 0.5f);
    replacement->set_continued_flag(&continued);
    player.replace(std::move(replacement));
    CHECK(continued.load(std::memory_order_acquire));
    CHECK(player.paused());
    CHECK(player.position() == 24000);

    // Different-format replace scales position and preserves paused state.
    player.replace(std::make_unique<StubSoundSource>(1, 24000, 24000 * 5, 0.2f, 0.2f));
    CHECK(player.paused());
    REQUIRE(player.format() != nullptr);
    CHECK(player.format()->channels == 1);
    CHECK(player.format()->sample_rate == 24000);
    CHECK(player.position() == 12000);

    // Throwing source ends cleanly without terminating the process.
    player.play(std::make_unique<StubSoundSource>(2, 48000, 48000, 0.0f, 0.0f, true));
    const auto err_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!player.finished() && std::chrono::steady_clock::now() < err_deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(player.finished());

    player.stop();
    CHECK_FALSE(player.loaded());
    CHECK(player.format() == nullptr);
}

namespace {

std::vector<std::uint8_t> make_akd_payload(float loudness_gain, float downmix_gain,
                                           std::span<const WemEnvelopePoint> points, float peak_db) {
    std::vector<std::uint8_t> payload;
    ByteWriter out(payload);
    out.u32(std::bit_cast<std::uint32_t>(loudness_gain));
    out.u32(std::bit_cast<std::uint32_t>(downmix_gain));
    out.u32(static_cast<std::uint32_t>(points.size()));
    out.u32(std::bit_cast<std::uint32_t>(peak_db));
    for (const auto& pt : points) {
        out.u32(pt.position);
        out.u16(pt.attenuation);
    }
    return payload;
}

std::vector<std::uint8_t> insert_chunk_before_data(std::span<const std::uint8_t> wem, std::string_view tag,
                                                   std::span<const std::uint8_t> payload) {
    std::vector<std::uint8_t> chunks;
    std::span<const std::uint8_t> data;
    for (const auto& chunk : riff_chunks(wem)) {
        const std::string_view name(chunk.tag.data(), chunk.tag.size());
        if (name == "data") {
            data = chunk.payload;
        } else {
            const auto bytes = chunk_bytes(name, chunk.payload);
            chunks.insert(chunks.end(), bytes.begin(), bytes.end());
        }
    }
    const auto extra = chunk_bytes(tag, payload);
    chunks.insert(chunks.end(), extra.begin(), extra.end());
    return riff_wave(chunks, data);
}

Pcm make_decay_2s(int sr = 48000) {
    Pcm pcm{1, sr, std::vector<float>(static_cast<std::size_t>(sr) * 2)};
    for (std::size_t i = 0; i < pcm.frames(); ++i) {
        const double t = static_cast<double>(i) / sr;
        const double env = t < 0.2 ? 0.8 : 0.8 * std::exp(-(t - 0.2) * 3.0);
        pcm.samples[i] = static_cast<float>(env * std::sin(2.0 * std::numbers::pi * 440.0 * t));
    }
    return pcm;
}

Pcm make_quiet_1s(int sr = 48000) {
    Pcm pcm{1, sr, std::vector<float>(static_cast<std::size_t>(sr))};
    for (std::size_t i = 0; i < pcm.frames(); ++i) {
        const double t = static_cast<double>(i) / sr;
        const double env = 0.05 * std::exp(-std::max(0.0, t - 0.2) * 2.0);
        pcm.samples[i] = static_cast<float>(env * std::sin(2.0 * std::numbers::pi * 440.0 * t));
    }
    return pcm;
}

Pcm make_mid_burst_1s(int sr = 48000) {
    Pcm pcm{1, sr, std::vector<float>(static_cast<std::size_t>(sr))};
    for (std::size_t i = 0; i < pcm.frames(); ++i) {
        const double t = static_cast<double>(i) / sr;
        const double env =
            (i >= static_cast<std::size_t>(sr / 2) && i < static_cast<std::size_t>(sr / 2 + sr / 10)) ? 0.9 : 0.01;
        pcm.samples[i] = static_cast<float>(env * std::sin(2.0 * std::numbers::pi * 440.0 * t));
    }
    return pcm;
}

float eval_runtime_envelope(const WemHdrEnvelope& env, std::uint32_t sample) {
    REQUIRE(!env.points.empty());
    std::uint16_t att = env.points.back().attenuation;
    float value = static_cast<float>(att);
    for (std::size_t i = 0; i + 1 < env.points.size(); ++i) {
        const auto& a = env.points[i];
        const auto& b = env.points[i + 1];
        if (sample >= a.position && sample < b.position) {
            const float dt = static_cast<float>(static_cast<std::int32_t>(b.position - a.position));
            const float da = static_cast<float>(b.attenuation) - static_cast<float>(a.attenuation);
            value = static_cast<float>(a.attenuation) +
                    da * static_cast<float>(static_cast<std::int32_t>(sample - a.position)) / dt;
            break;
        }
    }
    return -value - env.peak_db;
}

}  // namespace

TEST_CASE("WEM loudness normalization gain matches Wwise 2019.2.14 references") {
    // Verified with WwiseConsole 2019.2.14.7616.
    CHECK(wem_loudness_normalization_gain(make_decay_2s()) == Catch::Approx(0.236487f).epsilon(0.005));
    CHECK(wem_loudness_normalization_gain(make_quiet_1s()) == Catch::Approx(3.322872f).epsilon(0.005));
    CHECK(wem_loudness_normalization_gain(make_mid_burst_1s()) == Catch::Approx(0.242028f).epsilon(0.005));

    const Pcm silent{1, 48000, std::vector<float>(24000, 0.0f)};
    CHECK(wem_loudness_normalization_gain(silent) == 1.0f);
}

TEST_CASE("WEM HDR envelope matches Wwise 2019.2.14 references and satisfies runtime invariants") {
    const auto decay = wem_hdr_envelope(make_decay_2s());
    REQUIRE(decay.points.size() >= 2);
    CHECK(decay.peak_db == Catch::Approx(-4.0f));
    CHECK(decay.points.front().position == 0);
    CHECK(decay.points.front().attenuation == 4);
    CHECK(decay.points.back().attenuation >= 50);

    const auto burst = wem_hdr_envelope(make_mid_burst_1s());
    REQUIRE(burst.points.size() >= 3);
    CHECK(burst.peak_db == Catch::Approx(-3.0f));
    CHECK(burst.points.front().position == 0);
    CHECK(burst.points.front().attenuation >= 41);
    CHECK(burst.points.front().attenuation <= 43);
    CHECK(eval_runtime_envelope(burst, 24480) == Catch::Approx(0.0f).margin(0.5f));
    CHECK(eval_runtime_envelope(burst, 0) < -30.0f);

    const Pcm silent_pcm{1, 48000, std::vector<float>(24000, 0.0f)};
    const auto silent = wem_hdr_envelope(silent_pcm);
    REQUIRE(!silent.points.empty());
    CHECK(silent.points.front().position == 0);
    CHECK(silent.points.front().attenuation == 96);
    CHECK(silent.peak_db == -96.0f);

    // Stereo with energy only in right channel takes max across channels.
    Pcm right_only{2, 48000, std::vector<float>(4800 * 2, 0.0f)};
    for (std::size_t i = 0; i < right_only.frames(); ++i) {
        right_only.samples[i * 2 + 1] =
            static_cast<float>(0.8 * std::sin(2.0 * std::numbers::pi * 440.0 * i / 48000.0));
    }
    const auto stereo_env = wem_hdr_envelope(right_only);
    CHECK(stereo_env.peak_db == Catch::Approx(-4.0f));

    // 30-second modulated sound stays within the point cap and satisfies GetAnalyzedEnvelope invariants.
    Pcm long_mod{1, 48000, std::vector<float>(48000 * 30)};
    for (std::size_t i = 0; i < long_mod.frames(); ++i) {
        const double t = static_cast<double>(i) / 48000.0;
        const double amp = 0.05 + 0.75 * std::abs(std::sin(2.0 * std::numbers::pi * 1.5 * t));
        long_mod.samples[i] = static_cast<float>(amp * std::sin(2.0 * std::numbers::pi * 330.0 * t));
    }
    const auto long_env = wem_hdr_envelope(long_mod);
    REQUIRE(long_env.points.size() <= 256);
    CHECK(long_env.points.front().position == 0);
    std::uint16_t min_att = long_env.points.front().attenuation;
    for (std::size_t i = 1; i < long_env.points.size(); ++i) {
        CHECK(long_env.points[i].position > long_env.points[i - 1].position);
        CHECK(long_env.points[i].position - long_env.points[i - 1].position <=
              static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()));
        min_att = std::min(min_att, long_env.points[i].attenuation);
    }
    CHECK(long_env.peak_db == -static_cast<float>(min_att));
    bool saw_peak = false;
    for (std::uint32_t pos = 0; pos < long_mod.frames(); pos += 4800) {
        const float env_db = eval_runtime_envelope(long_env, pos);
        CHECK(env_db <= 0.001f);
        CHECK(env_db >= -96.001f);
        if (env_db > -0.5f) {
            saw_peak = true;
        }
    }
    CHECK(saw_peak);
}

TEST_CASE("encode_like recalculates akd chunks across Vorbis, Opus, PTADPCM, and PCM") {
    const Pcm orig_pcm = make_quiet_1s();
    Pcm repl_pcm = make_decay_2s();
    repl_pcm.loop = PcmLoop{4800, 48000};
    repl_pcm.markers.push_back({9600, 1, "M1"});

    const std::array<WemEnvelopePoint, 2> dummy_pts{{{0, 20}, {24000, 40}}};
    const auto akd_both = make_akd_payload(2.0f, 1.0f, dummy_pts, -20.0f);
    const auto akd_loud_only = make_akd_payload(2.0f, 1.0f, {}, 0.0f);
    const auto akd_env_only = make_akd_payload(1.0f, 1.0f, dummy_pts, -20.0f);
    const auto akd_downmix_only = make_akd_payload(1.0f, std::numbers::sqrt2_v<float>, {}, 0.0f);

    // Build templates for Vorbis, Opus 0x3040, PTADPCM 0x8311, and PCM 0xFFFE.
    const auto vorbis_tpl = encode_wem(orig_pcm, 7);

    std::vector<std::uint8_t> opus_fmt;
    {
        ByteWriter out(opus_fmt);
        out.u16(0x3040);
        out.u16(1);
        out.u32(48000);
        out.u32(6000);
        out.u16(0);
        out.u16(0);
        out.u16(16);
        out.u16(0);
        out.u32((0x4u << 12) | (1u << 8) | 1u);
        out.u32(48000);
        out.u32(0);
        out.u32(48000);
    }
    const auto opus_tpl =
        encode_opus_like(riff_wave(chunk_bytes("fmt ", opus_fmt), std::vector<std::uint8_t>(64, 0)), orig_pcm);

    std::vector<std::uint8_t> pt_fmt;
    {
        ByteWriter out(pt_fmt);
        out.u16(0x8311);
        out.u16(1);
        out.u32(48000);
        out.u32(27000);
        out.u16(0x24);
        out.u16(4);
        out.u16(6);
        out.u16(0);
        out.u32((0x4u << 12) | (1u << 8) | 1u);
    }
    const auto pt_tpl = riff_wave(chunk_bytes("fmt ", pt_fmt), std::vector<std::uint8_t>(0x24, 0));
    const auto pcm_tpl = make_pcm_extensible_wem(1, 48000, 16, false);

    const std::vector<std::pair<std::string, std::vector<std::uint8_t>>> codecs{
        {"vorbis", vorbis_tpl},
        {"opus", opus_tpl},
        {"ptadpcm", pt_tpl},
        {"pcm", pcm_tpl},
    };

    for (const auto& [name, tpl] : codecs) {
        CAPTURE(name);
        // No akd -> no akd.
        CHECK_FALSE(read_wem_analysis_header(encode_like(tpl, repl_pcm)).has_value());

        // Loudness + HDR envelope + loop + marker.
        const auto with_both = insert_chunk_before_data(tpl, "akd ", akd_both);
        const auto replaced_both = encode_like(with_both, repl_pcm);
        const auto hdr_both = read_wem_analysis_header(replaced_both);
        REQUIRE(hdr_both.has_value());
        CHECK(hdr_both->loudness_gain == Catch::Approx(0.236487f).epsilon(0.005));
        CHECK(hdr_both->downmix_gain == 1.0f);
        CHECK(hdr_both->envelope_points > 0);
        CHECK(hdr_both->envelope_peak == Catch::Approx(-4.0f));
        const auto dec = decode_sound(replaced_both, name + ".wem");
        CHECK(dec.channels == 1);
        CHECK(dec.loop.has_value());
        REQUIRE(dec.markers.size() == 1);
        CHECK(dec.markers[0].frame == 9600);

        // Verify chunk order: akd before cue/data and after smpl.
        int smpl_idx = -1, akd_idx = -1, cue_idx = -1, data_idx = -1, idx = 0;
        for (const auto& chunk : riff_chunks(replaced_both)) {
            const std::string_view tag(chunk.tag.data(), chunk.tag.size());
            if (tag == "smpl")
                smpl_idx = idx;
            else if (tag == "akd ")
                akd_idx = idx;
            else if (tag == "cue ")
                cue_idx = idx;
            else if (tag == "data")
                data_idx = idx;
            ++idx;
        }
        CHECK(smpl_idx < akd_idx);
        CHECK(akd_idx < cue_idx);
        CHECK(cue_idx < data_idx);
    }

    // Loudness-only akd on Vorbis -> 16-byte akd with recalculated loudness and zero envelope.
    {
        const auto with_loud = insert_chunk_before_data(vorbis_tpl, "akd ", akd_loud_only);
        const auto replaced = encode_like(with_loud, repl_pcm);
        const auto payload = riff_chunk(replaced, "akd ");
        REQUIRE(payload.has_value());
        CHECK(payload->size() == 16);
        const auto hdr = read_wem_analysis_header(replaced);
        REQUIRE(hdr.has_value());
        CHECK(hdr->loudness_gain == Catch::Approx(0.236487f).epsilon(0.005));
        CHECK(hdr->downmix_gain == 1.0f);
        CHECK(hdr->envelope_points == 0);
        CHECK(hdr->envelope_peak == 0.0f);
    }

    // Envelope-only akd on Vorbis -> loudness stays 1.0f, envelope recalculated.
    {
        const auto with_env = insert_chunk_before_data(vorbis_tpl, "akd ", akd_env_only);
        const auto replaced = encode_like(with_env, repl_pcm);
        const auto hdr = read_wem_analysis_header(replaced);
        REQUIRE(hdr.has_value());
        CHECK(hdr->loudness_gain == 1.0f);
        CHECK(hdr->envelope_points > 0);
        CHECK(hdr->envelope_peak == Catch::Approx(-4.0f));
    }

    // Downmix-only akd -> omitted on replacement.
    {
        const auto with_downmix = insert_chunk_before_data(vorbis_tpl, "akd ", akd_downmix_only);
        const auto replaced = encode_like(with_downmix, repl_pcm);
        CHECK_FALSE(read_wem_analysis_header(replaced).has_value());
    }
}

TEST_CASE("source_file_path and export_media preserve sanitized source subfolders") {
    namespace fs = std::filesystem;
    const auto tmp = fs::temp_directory_path() /
                     ("wq_source_subfolders-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }
    } cleanup{tmp};

    const auto xml = tmp / "SoundbanksInfo.xml";
    {
        std::ofstream out(xml, std::ios::binary);
        out << R"xml(<?xml version="1.0" encoding="utf-8"?>
<SoundBanksInfo>
  <SoundBanks>
    <SoundBank Id="10" Language="SFX">
      <ShortName>alpha</ShortName>
      <Media>
        <File Id="5001" Language="SFX">
          <ShortName>dog_tags\hangar\dt_tab_01.wav</ShortName>
        </File>
        <File Id="5002" Language="SFX">
          <ShortName>C:\..\con\bad:name?.wav</ShortName>
        </File>
      </Media>
    </SoundBank>
  </SoundBanks>
</SoundBanksInfo>
)xml";
    }

    auto names = std::make_shared<wwiser::Names>();
    REQUIRE(names->load_soundbanks_xml(xml));
    CHECK(wq::source_file_path(names.get(), 5001, "SFX") == fs::path("dog_tags") / "hangar" / "dt_tab_01");
    CHECK(wq::source_file_path(names.get(), 5002, "SFX") == fs::path("_con") / "bad_name_");
    CHECK(wq::source_file_path(names.get(), 9999, "SFX").empty());

    const auto make_bank = [](std::uint32_t bank_id) {
        BankBuilder didx;
        BankBuilder data;
        const std::vector<std::uint8_t> wem(16, 0x22);
        for (const std::uint32_t id : {5001u, 5002u, 5003u}) {
            didx.u32(id).u32(static_cast<std::uint32_t>(data.data().size())).u32(static_cast<std::uint32_t>(wem.size()));
            for (const auto b : wem) data.u8(b);
        }
        BankBuilder bkhd;
        bkhd.u32(135).u32(bank_id).u32(0).u32(0).u32(0);
        BankBuilder hirc;
        hirc.u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("DIDX", didx).chunk("DATA", data).chunk("HIRC", hirc);
        return bank.data();
    };
    const auto write_file = [](const fs::path& file, const std::vector<std::uint8_t>& bytes) {
        fs::create_directories(file.parent_path());
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    const auto bank_a = tmp / "alpha.bnk";
    const auto bank_b = tmp / "beta.bnk";
    write_file(bank_a, make_bank(10));
    write_file(bank_b, make_bank(11));

    wq::LoadBatch batch;
    batch.banks.push_back({{bank_a, tmp, wq::FileKind::Bank}, wwiser::parse_bank_file(bank_a)});
    batch.banks.push_back({{bank_b, tmp, wq::FileKind::Bank}, wwiser::parse_bank_file(bank_b)});
    wq::Workspace workspace;
    workspace.add(std::move(batch));
    workspace.set_names(names);

    const auto jobs = wq::audio::bank_media_jobs(workspace, workspace.roots());
    // Readable + source subfolders (5001 & 5002 deduplicated across both banks; 5003 falls back per bank).
    {
        MediaExportOptions opts;
        opts.folder = tmp / "out_readable";
        opts.naming = MediaNaming::Readable;
        opts.source_subfolders = true;
        const auto report = export_media(workspace, jobs, opts);
        CHECK(report.failures.empty());
        CHECK(report.written == 4);
        CHECK(fs::is_regular_file(opts.folder / "dog_tags" / "hangar" / "dt_tab_01 [5001].wem"));
        CHECK(fs::is_regular_file(opts.folder / "_con" / "bad_name_ [5002].wem"));
        CHECK(fs::is_regular_file(opts.folder / "alpha" / "5003.wem"));
        CHECK(fs::is_regular_file(opts.folder / "beta" / "5003.wem"));
    }
    // Id + source subfolders.
    {
        MediaExportOptions opts;
        opts.folder = tmp / "out_id";
        opts.naming = MediaNaming::Id;
        opts.source_subfolders = true;
        const auto report = export_media(workspace, jobs, opts);
        CHECK(report.failures.empty());
        CHECK(report.written == 4);
        CHECK(fs::is_regular_file(opts.folder / "dog_tags" / "hangar" / "5001.wem"));
        CHECK(fs::is_regular_file(opts.folder / "_con" / "5002.wem"));
        CHECK(fs::is_regular_file(opts.folder / "alpha" / "5003.wem"));
        CHECK(fs::is_regular_file(opts.folder / "beta" / "5003.wem"));
    }
}

TEST_CASE("all_media_jobs keeps each bank's own embedded copy when media IDs collide") {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "wq_audio_export_copy_scope";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp);
    struct Cleanup {
        fs::path path;
        ~Cleanup() {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } cleanup{tmp};

    const auto make_bank = [](std::uint32_t bank_id, const std::vector<std::uint8_t>& wem) {
        BankBuilder bkhd;
        bkhd.u32(135).u32(bank_id).u32(0).u32(0).u32(0);
        BankBuilder didx;
        didx.u32(30001).u32(0).u32(static_cast<std::uint32_t>(wem.size()));
        BankBuilder data;
        for (const auto b : wem) {
            data.u8(b);
        }
        BankBuilder hirc;
        hirc.u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("DIDX", didx).chunk("DATA", data).chunk("HIRC", hirc);
        return bank.data();
    };
    const auto write_file = [](const fs::path& file, const std::vector<std::uint8_t>& bytes) {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    };
    const auto read_file = [](const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), {});
    };

    const std::vector<std::uint8_t> wem_a(24, 0xAA);
    const std::vector<std::uint8_t> wem_b(32, 0xBB);
    const auto bank_a = tmp / "Alpha.bnk";
    const auto bank_b = tmp / "Beta.bnk";
    write_file(bank_a, make_bank(1, wem_a));
    write_file(bank_b, make_bank(2, wem_b));

    for (const bool reverse : {false, true}) {
        wq::LoadBatch batch;
        const auto first = reverse ? bank_b : bank_a;
        const auto second = reverse ? bank_a : bank_b;
        batch.banks.push_back({{first, tmp, wq::FileKind::Bank}, wwiser::parse_bank_file(first)});
        batch.banks.push_back({{second, tmp, wq::FileKind::Bank}, wwiser::parse_bank_file(second)});
        wq::Workspace workspace;
        workspace.add(std::move(batch));

        MediaExportOptions opts;
        opts.folder = tmp / (reverse ? "out_ba" : "out_ab");
        const auto report = export_media(workspace, all_media_jobs(workspace), opts);
        CHECK(report.failures.empty());
        CHECK(report.written == 2);
        CHECK(read_file(opts.folder / "Alpha" / "30001.wem") == wem_a);
        CHECK(read_file(opts.folder / "Beta" / "30001.wem") == wem_b);
    }
}

TEST_CASE("convert_files rejects colliding targets and write_bytes_exclusive never overwrites") {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "wq_batch_convert_conflict";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp);
    struct Cleanup {
        fs::path path;
        ~Cleanup() {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } cleanup{tmp};

    const auto make_wav = [](std::size_t frames, float amp) {
        Pcm pcm{1, 48000, std::vector<float>(frames, amp)};
        return wav_file(pcm, WavSample::Pcm16);
    };
    const auto a = tmp / "1" / "sample.wav";
    const auto b = tmp / "2" / "sample.wav";
    const auto c = tmp / "3" / "sample.ogg";
    const auto out = tmp / "out";
    wq::write_bytes(a, make_wav(4800, 0.1f));
    wq::write_bytes(b, make_wav(9600, 0.2f));
    const EncodeSettings ogg{.format = SoundFormat::Ogg, .quality = 5.0f};
    wq::write_bytes(c, encode_sound(Pcm{1, 48000, std::vector<float>(4800, 0.3f)}, ogg));

    const EncodeSettings settings{.format = SoundFormat::Wav, .bits = 16};
    const std::vector<ConvertJob> jobs = {
        {a, out / "sample.wav"},
        {b, out / "sample.wav"},
        {c, out / "sample.wav"},
    };
    const auto report = convert_files(jobs, settings, false);
    CHECK(report.converted == 1);
    CHECK(report.skipped == 0);
    CHECK(report.failures.size() == 2);
    REQUIRE(fs::is_regular_file(out / "sample.wav"));
    const auto decoded = decode_sound(wq::read_bytes(out / "sample.wav"), "sample.wav");
    CHECK(decoded.frames() == 4800);

    // Exclusive write must refuse to overwrite an existing file.
    const auto marker = tmp / "marker.bin";
    const std::vector<std::uint8_t> first_data = {1, 2, 3};
    const std::vector<std::uint8_t> second_data = {4, 5, 6, 7};
    CHECK(wq::write_bytes_exclusive(marker, first_data));
    CHECK_FALSE(wq::write_bytes_exclusive(marker, second_data));
    CHECK(wq::read_bytes(marker) == first_data);
}

TEST_CASE("export_media matches MediaReader bytes across disk bank, edited bank, and package") {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "wq_audio_export_media_reader";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp);
    struct Cleanup {
        fs::path path;
        ~Cleanup() {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } cleanup{tmp};

    const auto make_bank = [](std::uint32_t bank_id, std::uint32_t wem_id, const std::vector<std::uint8_t>& wem) {
        BankBuilder bkhd;
        bkhd.u32(135).u32(bank_id).u32(0).u32(0).u32(0);
        BankBuilder didx;
        didx.u32(wem_id).u32(0).u32(static_cast<std::uint32_t>(wem.size()));
        BankBuilder data;
        for (const auto b : wem) {
            data.u8(b);
        }
        BankBuilder hirc;
        hirc.u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("DIDX", didx).chunk("DATA", data).chunk("HIRC", hirc);
        return bank.data();
    };
    const auto make_pck = [](std::uint32_t wem_id, const std::vector<std::uint8_t>& wem) {
        BankBuilder langs;
        langs.u32(1).u32(12).u32(0).u8('s').u8('f').u8('x').u8(0);
        BankBuilder sounds;
        sounds.u32(1);
        const std::uint32_t header_size = static_cast<std::uint32_t>(5 * 4 + langs.data().size() + 4 + (4 + 20) + 4);
        const std::uint32_t data_offset = 8 + header_size;
        sounds.u32(wem_id).u32(1).u32(static_cast<std::uint32_t>(wem.size())).u32(data_offset).u32(0);
        BankBuilder empty;
        empty.u32(0);
        BankBuilder pck;
        pck.tag("AKPK").u32(header_size).u32(1);
        pck.u32(static_cast<std::uint32_t>(langs.data().size()));
        pck.u32(4).u32(static_cast<std::uint32_t>(sounds.data().size())).u32(4);
        for (const auto& chunk : {langs.data(), empty.data(), sounds.data(), empty.data(), wem}) {
            for (const auto b : chunk) {
                pck.u8(b);
            }
        }
        return pck.data();
    };

    const std::vector<std::uint8_t> wem_disk(48, 0x1A);
    const std::vector<std::uint8_t> wem_edited_orig(32, 0x2B);
    const std::vector<std::uint8_t> wem_edited_new(64, 0x3C);
    const std::vector<std::uint8_t> wem_pkg(80, 0x4D);

    const auto disk_bnk = tmp / "Disk.bnk";
    const auto edited_bnk = tmp / "Edited.bnk";
    const auto pkg_file = tmp / "Stream.pck";
    wq::write_bytes(disk_bnk, make_bank(1, 1001, wem_disk));
    wq::write_bytes(edited_bnk, make_bank(2, 1002, wem_edited_orig));
    wq::write_bytes(pkg_file, make_pck(1003, wem_pkg));

    wq::Workspace ws;
    const wq::InputFile inputs[] = {{disk_bnk, tmp, wq::FileKind::Bank, true},
                                    {edited_bnk, tmp, wq::FileKind::Bank, true},
                                    {pkg_file, tmp, wq::FileKind::Package, true}};
    ws.add(wq::load_inputs(inputs, {}, {}));
    ws.replace_media(1002, wem_edited_new, "edited.wem");

    MediaExportOptions opts;
    opts.folder = tmp / "out";
    const auto report = export_media(ws, all_media_jobs(ws), opts);
    CHECK(report.failures.empty());
    CHECK(report.written == 3);
    CHECK(wq::read_bytes(opts.folder / "Disk" / "1001.wem") == wem_disk);
    CHECK(wq::read_bytes(opts.folder / "Edited" / "1002.wem") == wem_edited_new);
    CHECK(wq::read_bytes(opts.folder / "Stream" / "1003.wem") == wem_pkg);
}

TEST_CASE("WEM decoder memory matches all Wwise-measured mono and stereo setups") {
    struct Reference {
        int channels;
        int sample_rate;
        int quality;
        long small_block;
        long large_block;
        std::uint32_t x86;
        std::uint32_t x64;
    };
    constexpr Reference kReferences[] = {
        {1, 48000, 0, 256, 2048, 17892, 18292},  {1, 48000, 1, 256, 2048, 15492, 15892},
        {1, 48000, 2, 256, 2048, 16192, 16616},  {1, 48000, 3, 256, 2048, 16872, 17296},
        {1, 48000, 4, 256, 2048, 18180, 18636},  {1, 48000, 5, 256, 2048, 19956, 20436},
        {1, 48000, 6, 256, 2048, 20128, 20608},  {1, 48000, 7, 256, 2048, 18436, 18916},
        {1, 48000, 8, 256, 2048, 20904, 21400},  {1, 48000, 9, 256, 2048, 21480, 21976},
        {1, 48000, 10, 256, 2048, 21480, 21976}, {1, 8000, 0, 512, 512, 13788, 14032},
        {1, 8000, 1, 512, 512, 13788, 14032},    {1, 8000, 2, 512, 512, 13788, 14032},
        {1, 8000, 3, 512, 512, 13788, 14032},    {1, 8000, 4, 512, 512, 13788, 14032},
        {1, 8000, 5, 512, 512, 13788, 14032},    {1, 8000, 6, 512, 512, 13788, 14032},
        {1, 8000, 7, 512, 512, 13788, 14032},    {1, 8000, 8, 512, 512, 13788, 14032},
        {1, 8000, 9, 512, 512, 13788, 14032},    {1, 8000, 10, 512, 512, 13788, 14032},
        {1, 16000, 1, 512, 1024, 17692, 18116},  {1, 16000, 2, 512, 1024, 17692, 18116},
        {1, 16000, 3, 512, 1024, 17692, 18116},  {1, 16000, 4, 512, 1024, 17692, 18116},
        {1, 16000, 5, 512, 1024, 18892, 19332},  {1, 16000, 6, 512, 1024, 18892, 19332},
        {1, 16000, 7, 512, 1024, 18892, 19332},  {1, 16000, 8, 512, 1024, 18892, 19332},
        {1, 16000, 9, 512, 1024, 18892, 19332},  {1, 16000, 10, 512, 1024, 18892, 19332},
        {1, 16000, 0, 1024, 1024, 16452, 16848}, {2, 48000, 0, 256, 2048, 15116, 15532},
        {2, 48000, 1, 256, 2048, 13300, 13716},  {2, 48000, 2, 256, 2048, 14316, 14764},
        {2, 48000, 3, 256, 2048, 14540, 14988},  {2, 48000, 4, 256, 2048, 16080, 16560},
        {2, 48000, 5, 256, 2048, 16596, 17076},  {2, 48000, 6, 256, 2048, 18240, 18736},
        {2, 48000, 7, 256, 2048, 18240, 18736},  {2, 48000, 8, 256, 2048, 19488, 19984},
        {2, 48000, 9, 256, 2048, 19776, 20272},  {2, 48000, 10, 256, 2048, 19776, 20272},
        {2, 8000, 0, 512, 512, 9200, 9436},      {2, 8000, 1, 512, 512, 9200, 9436},
        {2, 8000, 2, 512, 512, 9200, 9436},      {2, 8000, 3, 512, 512, 9200, 9436},
        {2, 8000, 4, 512, 512, 9200, 9436},      {2, 8000, 5, 512, 512, 9200, 9436},
        {2, 8000, 6, 512, 512, 9200, 9436},      {2, 8000, 7, 512, 512, 9200, 9436},
        {2, 8000, 8, 512, 512, 9200, 9436},      {2, 8000, 9, 512, 512, 9200, 9436},
        {2, 8000, 10, 512, 512, 9200, 9436},     {2, 16000, 1, 512, 1024, 13076, 13492},
        {2, 16000, 2, 512, 1024, 13076, 13492},  {2, 16000, 3, 512, 1024, 13076, 13492},
        {2, 16000, 4, 512, 1024, 13076, 13492},  {2, 16000, 5, 512, 1024, 15920, 16360},
        {2, 16000, 6, 512, 1024, 15920, 16360},  {2, 16000, 7, 512, 1024, 15920, 16360},
        {2, 16000, 8, 512, 1024, 15920, 16360},  {2, 16000, 9, 512, 1024, 15920, 16360},
        {2, 16000, 10, 512, 1024, 15920, 16360}, {2, 16000, 0, 1024, 1024, 13268, 13680},
    };
    for (const auto& ref : kReferences) {
        CAPTURE(ref.channels, ref.sample_rate, ref.quality);
        VorbisEncoder encoder(ref.channels, ref.sample_rate, static_cast<float>(ref.quality) / 10.0f);
        REQUIRE(encoder.block_size(0) == ref.small_block);
        REQUIRE(encoder.block_size(1) == ref.large_block);
        const WemDecoderMemory from_vorbis = wem_decoder_memory(encoder.setup_packet(), ref.channels);
        CHECK(from_vorbis.x86 == ref.x86);
        CHECK(from_vorbis.x64 == ref.x64);

        const WemSetup setup = to_wem_setup(encoder.setup_packet(), ref.channels);
        const WemDecoderMemory from_wem = wem_decoder_memory_from_wem_setup(setup.bytes, ref.channels);
        CHECK(from_wem.x86 == ref.x86);
        CHECK(from_wem.x64 == ref.x64);
    }
}

TEST_CASE("WEM decoder memory is consistent across unmeasured uncoupled and multichannel setups") {
    struct Case {
        int channels;
        int sample_rate;
        int quality;
        bool coupling;
    };
    constexpr Case kCases[] = {
        {2, 48000, 0, false}, {2, 48000, 7, false}, {3, 48000, 0, false}, {3, 48000, 7, false},
        {4, 48000, 0, false}, {4, 48000, 7, false}, {6, 8000, 0, false},  {6, 16000, 0, false},
        {6, 16000, 5, false}, {6, 48000, 0, false}, {6, 48000, 7, false}, {8, 48000, 0, false},
        {8, 48000, 7, false}, {1, 4000, 7, false},  {1, 96000, 7, false}, {2, 96000, 7, true},
    };
    for (const auto& tc : kCases) {
        CAPTURE(tc.channels, tc.sample_rate, tc.quality, tc.coupling);
        VorbisEncoder encoder(tc.channels, tc.sample_rate, static_cast<float>(tc.quality) / 10.0f, tc.coupling);
        const WemSetup setup = to_wem_setup(encoder.setup_packet(), tc.channels);
        const WemDecoderMemory from_vorbis = wem_decoder_memory(encoder.setup_packet(), tc.channels);
        const WemDecoderMemory from_wem = wem_decoder_memory_from_wem_setup(setup.bytes, tc.channels);
        CHECK(from_vorbis.x86 == from_wem.x86);
        CHECK(from_vorbis.x64 == from_wem.x64);
        CHECK(from_vorbis.x86 > 0);
        CHECK(from_vorbis.x64 > from_vorbis.x86);
        CHECK(from_vorbis.x86 % 4 == 0);
        CHECK(from_vorbis.x64 % 4 == 0);
    }
}

TEST_CASE("encode_like falls back cleanly for Vorbis setups aoTuV does not reproduce") {
    const auto make_unreproducible_wem = [](const Pcm& pcm, bool coupling) {
        const auto base = make_vorbis_wem(pcm, 0.7f, coupling);
        WemVorbisFormat fmt = read_wem_vorbis_format(base);
        // Force a block-size mismatch so no aoTuV quality reproduces this setup.
        fmt.small_block = 7;
        fmt.large_block = 12;
        fmt.setup_hash = setup_hash(fmt.setup);
        std::vector<WemVorbisPacket> packets(8, {{0x00, 0x01}, false});
        return write_wem_vorbis(fmt, packets, 256);
    };

    // Mono with akd, loop, and markers.
    {
        Pcm mono{1, 48000, std::vector<float>(16000)};
        for (std::size_t i = 0; i < mono.frames(); ++i) {
            mono.samples[i] = 0.25f * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * i / 48000.0f);
        }
        mono.loop = PcmLoop{1000, 8000};
        mono.markers.push_back({2000, 1, "cue"});

        const auto orig_base = make_unreproducible_wem(mono, false);
        const auto orig_fmt = read_wem_vorbis_format(orig_base);
        const std::array<WemEnvelopePoint, 2> dummy_pts{{{0, 20}, {16000, 40}}};
        const auto orig_akd = make_akd_payload(2.0f, 1.0f, dummy_pts, -20.0f);
        const auto orig = [&] {
            const auto fmt_chunk = riff_chunk(orig_base, "fmt ");
            const auto data_chunk = riff_chunk(orig_base, "data");
            REQUIRE(fmt_chunk.has_value());
            REQUIRE(data_chunk.has_value());
            return riff_wave(wem_chunks({*fmt_chunk, std::nullopt, {}, 48000, 256, orig_akd}), *data_chunk);
        }();

        const auto replaced = encode_like(orig, mono);
        const auto out_fmt = read_wem_vorbis_format(replaced);
        const auto expected_mem = wem_decoder_memory_from_wem_setup(out_fmt.setup, out_fmt.channels);
        CHECK(out_fmt.setup_hash == setup_hash(out_fmt.setup));
        CHECK(out_fmt.decode_alloc == expected_mem.x86);
        CHECK(out_fmt.decode_alloc_x64 == expected_mem.x64);
        CHECK(out_fmt.channels == orig_fmt.channels);
        CHECK(out_fmt.sample_rate == orig_fmt.sample_rate);
        CHECK(out_fmt.channel_config == orig_fmt.channel_config);
        CHECK(out_fmt.seek_granularity == orig_fmt.seek_granularity);
        CHECK(read_wem_analysis_header(replaced).has_value());

        const auto decoded = decode_sound(replaced, "fallback_mono.wem");
        CHECK(decoded.channels == 1);
        CHECK(decoded.frames() == mono.frames());
        REQUIRE(decoded.loop.has_value());
        CHECK(decoded.loop->start == 1000);
        CHECK(decoded.loop->end == 8000);
        REQUIRE(decoded.markers.size() == 1);
        CHECK(decoded.markers[0].frame == 2000);
    }

    // Stereo fallback.
    {
        Pcm stereo{2, 48000, std::vector<float>(8192 * 2)};
        for (std::size_t i = 0; i < 8192; ++i) {
            stereo.samples[i * 2] = 0.25f * std::sin(2.0f * std::numbers::pi_v<float> * 440.0f * i / 48000.0f);
            stereo.samples[i * 2 + 1] = 0.25f * std::sin(2.0f * std::numbers::pi_v<float> * 880.0f * i / 48000.0f);
        }
        const auto orig = make_unreproducible_wem(stereo, true);
        const auto replaced = encode_like(orig, stereo);
        const auto out_fmt = read_wem_vorbis_format(replaced);
        const auto expected_mem = wem_decoder_memory_from_wem_setup(out_fmt.setup, out_fmt.channels);
        CHECK(out_fmt.decode_alloc == expected_mem.x86);
        CHECK(out_fmt.decode_alloc_x64 == expected_mem.x64);
        const auto decoded = decode_sound(replaced, "fallback_stereo.wem");
        CHECK(decoded.channels == 2);
        CHECK(decoded.frames() == stereo.frames());
    }

    // 5.1 fallback preserves WAV channel order across all 6 channels.
    {
        constexpr int tones[6] = {331, 443, 557, 71, 661, 773};
        Pcm surround{6, 48000, std::vector<float>(24000 * 6)};
        for (std::size_t i = 0; i < 24000; ++i) {
            for (int c = 0; c < 6; ++c) {
                surround.samples[i * 6 + c] =
                    0.25f * std::sin(2.0f * std::numbers::pi_v<float> * tones[c] * i / 48000.0f);
            }
        }
        const auto orig = make_unreproducible_wem(surround, false);
        const auto replaced = encode_like(orig, surround);
        const auto out_fmt = read_wem_vorbis_format(replaced);
        const auto expected_mem = wem_decoder_memory_from_wem_setup(out_fmt.setup, out_fmt.channels);
        CHECK(out_fmt.decode_alloc == expected_mem.x86);
        CHECK(out_fmt.decode_alloc_x64 == expected_mem.x64);
        const auto decoded = decode_sound(replaced, "fallback_51.wem");
        REQUIRE(decoded.channels == 6);
        for (int c = 0; c < 6; ++c) {
            CAPTURE(c);
            CHECK(dominant_tone(decoded, c, tones) == tones[c]);
        }
    }
}
