#pragma once

#include <cstdint>
#include <span>

// The decoder memory a Vorbis .wem asks for ("fmt " 0x34 and 0x38), matching
// Wwise's Tremor-derived low-memory decoder setup allocations on x86 and x64.

namespace wq::audio {

struct WemDecoderMemory {
    std::uint32_t x86 = 0;
    std::uint32_t x64 = 0;
};

// Computes Wwise's x86 and x64 decoder memory sizes from a standard Vorbis
// setup packet (type 5, "vorbis", codebooks through framing bit).
// Throws std::runtime_error if the setup is invalid or `channels <= 0`.
WemDecoderMemory wem_decoder_memory(std::span<const std::uint8_t> vorbis_setup, int channels);

// Computes the same sizes directly from a .wem Vorbis setup packet using
// codebook IDs from the bundled aoTuV 6.03 codebook library.
// Throws std::runtime_error if the setup is invalid, `channels <= 0`, or a
// codebook ID is missing from the library.
WemDecoderMemory wem_decoder_memory_from_wem_setup(std::span<const std::uint8_t> wem_setup, int channels);

}  // namespace wq::audio
