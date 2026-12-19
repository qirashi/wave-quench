#pragma once

#include <cstdint>
#include <span>
#include <vector>

// The setup header of .wem Vorbis: the standard one (Vorbis I spec, 4.2.4)
// without what never changes in .wem (time domain transforms, floor,
// mapping and window types, framing bit), and its codebooks given by their
// numbers in the .wem codebook library instead of whole.

namespace wq::audio {

struct WemSetup {
    std::vector<std::uint8_t> bytes;
    std::vector<bool> long_modes;  // for each mode, whether its blocks are long
    int mode_bits = 0;             // bits of the mode number in a packet
};

// Converts the standard setup packet of an encoder. Throws std::runtime_error
// if the setup is invalid or a codebook doesn't match the library.
WemSetup to_wem_setup(std::span<const std::uint8_t> vorbis_setup, int channels,
                      std::span<const std::uint16_t> codebook_suffix = {});

// Use the original's codebook IDs and verify their contents against the encoder.
WemSetup to_wem_setup_like(std::span<const std::uint8_t> vorbis_setup, int channels,
                           std::span<const std::uint8_t> original_setup);

}  // namespace wq::audio
