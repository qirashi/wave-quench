#pragma once

#include "audio/pcm.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// The ADPCM of Wwise, as vgmstream decodes it. The data is blocks of one
// frame per channel, channel after channel; every frame decodes on its own.
// The last block is filled up with silence.
//
// - PTADPCM (format 0x8311, Wwise 2019.1 and later): a frame is two whole
//   samples and a step index, then a nibble for each other sample; the
//   prediction is 2 * last - the one before, a table gives the step and the
//   next index of each nibble at each index.
// - IMA (format 0x0002, older Wwise): a frame of 0x24 bytes is the first
//   sample, the step index and a zero byte, then 63 nibbles of IMA ADPCM
//   (delta (2 * code + 1) * step / 8); the last nibble isn't played.

namespace wq::audio {

constexpr std::size_t kImaFrameSize = 0x24;

// Frames of a PTADPCM frame of `frame_size` bytes (0x24: 64).
std::size_t ptadpcm_frame_samples(std::size_t frame_size) noexcept;
constexpr std::size_t kImaFrameSamples = 64;

// Throws std::invalid_argument for a frame of less than 6 bytes.
std::vector<std::uint8_t> encode_ptadpcm(const Pcm& pcm, std::size_t frame_size);

std::vector<std::uint8_t> encode_wwise_ima(const Pcm& pcm);

}  // namespace wq::audio
