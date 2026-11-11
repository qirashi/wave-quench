#pragma once

#include <cstdint>
#include <optional>

// The decoder memory a Vorbis .wem asks for ("fmt " 0x34 and 0x38), as
// Wwise 2019.2 writes it. It depends only on the quality of the conversion
// settings, on mono or stereo and on the block sizes (which follow from the
// sample rate): measured on Wwise 2019.2.9 at 8–48 kHz, the same in the
// files of Tanks Blitz, Mir Tankov and Atomic Heart (Wwise 2021.1).

namespace wq::audio {

struct WemDecoderMemory {
    std::uint32_t x86 = 0;
    std::uint32_t x64 = 0;
};

// `quality` 0..10 as in Wwise, `channels` 1 or 2, block sizes in samples.
// None where it wasn't measured or the setup of aoTuV isn't the one of Wwise
// (mono at quality 0 and 1 with blocks of 256/2048).
std::optional<WemDecoderMemory> wem_decoder_memory(int channels, long small_block, long large_block, int quality);

}  // namespace wq::audio
