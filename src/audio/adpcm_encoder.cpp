#include "audio/adpcm_encoder.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <span>
#include <stdexcept>

namespace wq::audio {
namespace {

// ---------------------------------------------------------------- PTADPCM

constexpr std::size_t kPtHeader = 5;  // two samples and the index
constexpr int kPtIndices = 12;        // the table uses indices 0..11

struct PtStep {
    int delta = 0;
    int next = 0;  // index
};

// [index][nibble], as vgmstream's ptadpcm_decoder.c has it.
// clang-format off
constexpr std::array<std::array<PtStep, 16>, kPtIndices> kPtTable{{
    {{{-14, 2}, {-10, 2}, {-7, 1}, {-5, 1}, {-3, 0}, {-2, 0}, {-1, 0}, {0, 0},
      {0, 0}, {1, 0}, {2, 0}, {3, 0}, {5, 1}, {7, 1}, {10, 2}, {14, 2}}},
    {{{-28, 3}, {-20, 3}, {-14, 2}, {-10, 2}, {-7, 1}, {-5, 1}, {-3, 1}, {-1, 0},
      {1, 0}, {3, 1}, {5, 1}, {7, 1}, {10, 2}, {14, 2}, {20, 3}, {28, 3}}},
    {{{-56, 4}, {-40, 4}, {-28, 3}, {-20, 3}, {-14, 2}, {-10, 2}, {-6, 2}, {-2, 1},
      {2, 1}, {6, 2}, {10, 2}, {14, 2}, {20, 3}, {28, 3}, {40, 4}, {56, 4}}},
    {{{-112, 5}, {-80, 5}, {-56, 4}, {-40, 4}, {-28, 3}, {-20, 3}, {-12, 3}, {-4, 2},
      {4, 2}, {12, 3}, {20, 3}, {28, 3}, {40, 4}, {56, 4}, {80, 5}, {112, 5}}},
    {{{-224, 6}, {-160, 6}, {-112, 5}, {-80, 5}, {-56, 4}, {-40, 4}, {-24, 4}, {-8, 3},
      {8, 3}, {24, 4}, {40, 4}, {56, 4}, {80, 5}, {112, 5}, {160, 6}, {224, 6}}},
    {{{-448, 7}, {-320, 7}, {-224, 6}, {-160, 6}, {-112, 5}, {-80, 5}, {-48, 5}, {-16, 4},
      {16, 4}, {48, 5}, {80, 5}, {112, 5}, {160, 6}, {224, 6}, {320, 7}, {448, 7}}},
    {{{-896, 8}, {-640, 8}, {-448, 7}, {-320, 7}, {-224, 6}, {-160, 6}, {-96, 6}, {-32, 5},
      {32, 5}, {96, 6}, {160, 6}, {224, 6}, {320, 7}, {448, 7}, {640, 8}, {896, 8}}},
    {{{-1792, 9}, {-1280, 9}, {-896, 8}, {-640, 8}, {-448, 7}, {-320, 7}, {-192, 7}, {-64, 6},
      {64, 6}, {192, 7}, {320, 7}, {448, 7}, {640, 8}, {896, 8}, {1280, 9}, {1792, 9}}},
    {{{-3584, 10}, {-2560, 10}, {-1792, 9}, {-1280, 9}, {-896, 8}, {-640, 8}, {-384, 8}, {-128, 7},
      {128, 7}, {384, 8}, {640, 8}, {896, 8}, {1280, 9}, {1792, 9}, {2560, 10}, {3584, 10}}},
    {{{-7168, 11}, {-5120, 11}, {-3584, 10}, {-2560, 10}, {-1792, 9}, {-1280, 9}, {-768, 9}, {-256, 8},
      {256, 8}, {768, 9}, {1280, 9}, {1792, 9}, {2560, 10}, {3584, 10}, {5120, 11}, {7168, 11}}},
    {{{-14336, 11}, {-10240, 11}, {-7168, 11}, {-5120, 11}, {-3584, 10}, {-2560, 10}, {-1536, 10}, {-512, 9},
      {512, 9}, {1536, 10}, {2560, 10}, {3584, 10}, {5120, 11}, {7168, 11}, {10240, 11}, {14336, 11}}},
    {{{-28672, 11}, {-20480, 11}, {-14336, 11}, {-10240, 11}, {-7168, 11}, {-5120, 11}, {-3072, 11}, {-1024, 10},
      {1024, 10}, {3072, 11}, {5120, 11}, {7168, 11}, {10240, 11}, {14336, 11}, {20480, 11}, {28672, 11}}},
}};
// clang-format on

int clamp16(int value) noexcept {
    return std::clamp(value, static_cast<int>(std::numeric_limits<std::int16_t>::min()),
                      static_cast<int>(std::numeric_limits<std::int16_t>::max()));
}

void put_s16(std::uint8_t* out, int value) noexcept {
    const auto bits = static_cast<std::uint16_t>(static_cast<std::int16_t>(value));
    out[0] = static_cast<std::uint8_t>(bits);
    out[1] = static_cast<std::uint8_t>(bits >> 8);
}

void put_nibble(std::uint8_t* nibbles, std::size_t index, int nibble) noexcept {
    // low nibble first
    nibbles[index / 2] |= static_cast<std::uint8_t>(nibble << (index % 2 == 0 ? 0 : 4));
}

// The nibbles from `start` index, each the nearest to its sample; the squared
// error, or more than `limit` when it gets there first.
std::int64_t pt_nibbles(std::span<const int> samples, int start, std::int64_t limit, std::uint8_t* nibbles) {
    int index = start;
    int last = samples[1];
    int before = samples[0];
    std::int64_t error = 0;
    for (std::size_t i = 2; i < samples.size(); ++i) {
        const int predicted = 2 * last - before;
        int best = 0;
        int best_value = 0;
        int best_distance = std::numeric_limits<int>::max();
        for (int nibble = 0; nibble < 16; ++nibble) {
            const int value = clamp16(predicted + kPtTable[index][nibble].delta);
            const int distance = std::abs(value - samples[i]);
            if (distance < best_distance) {
                best = nibble;
                best_value = value;
                best_distance = distance;
            }
        }
        error += static_cast<std::int64_t>(best_distance) * best_distance;
        if (error > limit) {
            return error;
        }
        if (nibbles) {
            put_nibble(nibbles, i - 2, best);
        }
        index = kPtTable[index][best].next;
        before = last;
        last = best_value;
    }
    return error;
}

// The start index that decodes nearest, then the frame with it.
void pt_frame(std::span<const int> samples, std::uint8_t* frame) {
    int best_start = 0;
    std::int64_t best_error = std::numeric_limits<std::int64_t>::max();
    for (int start = 0; start < kPtIndices; ++start) {
        const auto error = pt_nibbles(samples, start, best_error, nullptr);
        if (error < best_error) {
            best_start = start;
            best_error = error;
        }
    }
    put_s16(frame, samples[0]);  // played first
    put_s16(frame + 2, samples[1]);
    frame[4] = static_cast<std::uint8_t>(best_start);
    pt_nibbles(samples, best_start, std::numeric_limits<std::int64_t>::max(), frame + kPtHeader);
}

// ---------------------------------------------------------------- IMA

constexpr std::array<int, 89> kImaSteps{
    7,    8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,   28,
    31,   34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,  118,
    130,  143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,  494,
    544,  598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878, 2066,
    2272, 2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845, 8630,
    9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
constexpr std::array<int, 8> kImaIndexMoves{-1, -1, -1, -1, 2, 4, 6, 8};
constexpr std::size_t kImaHeader = 4;  // sample, index, zero

// One frame; `index` goes on to the next frame.
void ima_frame(std::span<const int> samples, int& index, std::uint8_t* frame) {
    int last = samples[0];
    put_s16(frame, last);
    frame[2] = static_cast<std::uint8_t>(index);
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const int step = kImaSteps[static_cast<std::size_t>(index)];
        const int difference = samples[i] - last;
        int best = 0;
        int best_value = last;
        int best_distance = std::numeric_limits<int>::max();
        for (int code = 0; code < 8; ++code) {
            const int delta = ((code * 2 + 1) * step) >> 3;
            const int nibble = difference < 0 ? code | 8 : code;
            const int value = clamp16(difference < 0 ? last - delta : last + delta);
            const int distance = std::abs(value - samples[i]);
            if (distance < best_distance) {
                best = nibble;
                best_value = value;
                best_distance = distance;
            }
        }
        put_nibble(frame + kImaHeader, i - 1, best);
        last = best_value;
        index = std::clamp(index + kImaIndexMoves[static_cast<std::size_t>(best & 7)], 0, 88);
    }
}

// ---------------------------------------------------------------- blocks

// The samples of one channel for one frame, silence past the end.
std::vector<int> frame_samples(std::span<const std::int32_t> interleaved, int channels, int channel, std::size_t first,
                               std::size_t count) {
    std::vector<int> samples(count, 0);
    const std::size_t frames = interleaved.size() / static_cast<std::size_t>(channels);
    for (std::size_t i = 0; i < count && first + i < frames; ++i) {
        samples[i] = interleaved[(first + i) * static_cast<std::size_t>(channels) + static_cast<std::size_t>(channel)];
    }
    return samples;
}

template <typename EncodeFrame>
std::vector<std::uint8_t> encode_blocks(const Pcm& pcm, std::size_t frame_size, std::size_t samples_per_frame,
                                        EncodeFrame encode_frame) {
    if (pcm.channels <= 0) {
        throw std::invalid_argument("ADPCM needs at least one channel");
    }
    const auto interleaved = integer_samples(pcm, 16);
    const std::size_t blocks = (pcm.frames() + samples_per_frame - 1) / samples_per_frame;
    const auto channels = static_cast<std::size_t>(pcm.channels);
    std::vector<std::uint8_t> data(blocks * channels * frame_size, 0);
    for (std::size_t block = 0; block < blocks; ++block) {
        for (int channel = 0; channel < pcm.channels; ++channel) {
            const auto samples =
                frame_samples(interleaved, pcm.channels, channel, block * samples_per_frame, samples_per_frame);
            encode_frame(samples, channel,
                         data.data() + (block * channels + static_cast<std::size_t>(channel)) * frame_size);
        }
    }
    return data;
}

}  // namespace

std::size_t ptadpcm_frame_samples(std::size_t frame_size) noexcept {
    return frame_size > kPtHeader ? 2 + (frame_size - kPtHeader) * 2 : 0;
}

std::vector<std::uint8_t> encode_ptadpcm(const Pcm& pcm, std::size_t frame_size) {
    if (frame_size <= kPtHeader) {
        throw std::invalid_argument("a PTADPCM frame has at least 6 bytes");
    }
    return encode_blocks(pcm, frame_size, ptadpcm_frame_samples(frame_size),
                         [](std::span<const int> samples, int, std::uint8_t* frame) { pt_frame(samples, frame); });
}

std::vector<std::uint8_t> encode_wwise_ima(const Pcm& pcm) {
    std::vector<int> indices(static_cast<std::size_t>(std::max(pcm.channels, 0)), 0);
    return encode_blocks(pcm, kImaFrameSize, kImaFrameSamples,
                         [&indices](std::span<const int> samples, int channel, std::uint8_t* frame) {
                             ima_frame(samples, indices[static_cast<std::size_t>(channel)], frame);
                         });
}

}  // namespace wq::audio
