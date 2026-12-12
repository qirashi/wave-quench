#pragma once

#include "audio/pcm.h"

#include <span>

namespace wq::audio {

// Reconstruct the processed impulse response from Convolution Reverb media.
std::optional<Pcm> decode_convolution_ir(std::span<const std::uint8_t> media);

}  // namespace wq::audio
