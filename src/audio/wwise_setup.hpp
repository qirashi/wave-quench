#pragma once

#include <cstdint>
#include <span>
#include <vector>

// The setup header of Wwise Vorbis: the standard one (Vorbis I spec, 4.2.4)
// without what never changes in Wwise (time domain transforms, floor,
// mapping and window types, framing bit), and its codebooks given by their
// numbers in Wwise's codebook library instead of whole.

namespace wwtools::audio {

struct WwiseSetup {
    std::vector<std::uint8_t> bytes;
    std::vector<bool> long_modes;  // for each mode, whether its blocks are long
    int mode_bits = 0;             // bits of the mode number in a packet
};

// Converts the standard setup packet of an encoder. Throws std::runtime_error
// if it isn't valid or one of its codebooks isn't in the library.
WwiseSetup to_wwise_setup(std::span<const std::uint8_t> vorbis_setup, int channels);

}  // namespace wwtools::audio
