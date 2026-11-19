#pragma once

#include <cstdint>
#include <span>
#include <vector>

// What a replacement of a .wem is encoded as: the codec of the original when
// it can be encoded, else PCM (the game decodes PCM in any version; the
// sources in the banks get the codec of the new .wem when it is replaced).

namespace wq::audio {

enum class WemCodec : std::uint8_t { Pcm, ImaAdpcm, PtAdpcm, Vorbis, Opus };

// Opus .wem is always 48 kHz.
constexpr int kOpusSampleRate = 48000;

struct WemTarget {
    WemCodec codec = WemCodec::Pcm;
    int channels = 0;
    int sample_rate = 0;
};

// What a sound replacing `original` becomes. Throws std::runtime_error if the
// original isn't a .wem.
WemTarget replacement_target(std::span<const std::uint8_t> original);

// The "fmt " payload of a .wem. Throws std::runtime_error if it has none.
std::vector<std::uint8_t> wem_fmt(std::span<const std::uint8_t> wem);

// AkChannelConfig of the "fmt " (at 0x14, Wwise 2012 and later); for an older
// one the standard of that many channels (mono: centre, stereo: left and
// right; more: only the count).
std::uint32_t wem_channel_config(std::span<const std::uint8_t> fmt, int channels);

}  // namespace wq::audio
