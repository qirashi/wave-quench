#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <span>
#include <vector>

// An Opus .wem (format 0x3040) as Wwise 2019.2 writes it: a whole Ogg Opus
// stream in "data" (serial 0, vendor "Wwise", 20 ms packets, a page a second,
// the end trimmed by the last granule). "fmt " has 0x24 bytes: after
// WAVEFORMATEX (no block size, no bits) and 0x10 extra bytes come a zero,
// the channel config, the sample count, the offset of the last page in
// "data" and the sample count with the pre-skip. The average bytes per second
// is the data size per second of sound, rounded down.

namespace wq::audio {

// The sound is 48 kHz with the channels of the original (1 or 2); it is
// encoded with libopus at the original's bitrate, VBR. Throws
// std::runtime_error if it can't be encoded.
std::vector<std::uint8_t> encode_opus_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm);

}  // namespace wq::audio
