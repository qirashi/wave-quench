#include "audio/adpcm_encoder.h"
#include "audio/bits.h"
#include "audio/convolution_ir.h"
#include "audio/decoder.h"
#include "audio/live_mix.h"
#include "audio/mp3_encoder.h"
#include "audio/ogg_vorbis.h"
#include "audio/pcm.h"
#include "audio/riff.h"
#include "audio/riff_loop.h"
#include "audio/riff_markers.h"
#include "audio/vorbis_encoder.h"
#include "audio/wav_file.h"
#include "audio/wem_chunks.h"
#include "audio/wem_encoder.h"
#include "audio/wem_opus.h"
#include "audio/wem_pcm.h"
#include "audio/wem_setup.h"
#include "audio/wem_vorbis.h"
#include "core/parallel.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <numeric>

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
