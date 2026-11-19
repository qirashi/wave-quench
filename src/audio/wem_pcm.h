#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <span>
#include <vector>

// PCM and ADPCM .wem made to take the place of an original. The sound has
// the channels and the sample rate of the original; the loop and the markers
// go to "smpl" and "cue ".

namespace wq::audio {

// 16-bit PCM. A PCM original keeps its "fmt " with the fields of 16 bits;
// another gets Wwise's own (format 0xFFFE, 0x18 bytes, the channel config
// of the original).
std::vector<std::uint8_t> encode_pcm_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm);

// PTADPCM or IMA ADPCM as the original, with its frame size and "fmt ".
// Throws std::runtime_error if the original is neither.
std::vector<std::uint8_t> encode_adpcm_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm);

}  // namespace wq::audio
