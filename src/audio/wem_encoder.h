#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Making a .wem that can take the place of another: the same codec, sample
// rate and channels, so the game decodes it as the original (wem_format.h:
// a codec that can't be encoded becomes PCM).
// - Vorbis is encoded with aoTuV, whose codebooks are those of .wem, at a
//   quality whose setup is the original's. Where several give it (up to
//   24 kHz, 5 to 10 and others), the one whose bytes per second on the new
//   sound are nearest to the original's. If aoTuV does not reproduce the
//   original's setup at any quality, a compatible Wwise Vorbis setup is
//   generated with computed decoder memory sizes.
// - Opus with libopus at the original's bitrate (wem_opus.h).
// - PTADPCM and IMA ADPCM with the original's frames, PCM 16-bit (wem_pcm.h).
// Without an original, a .wem is made as Wwise makes Vorbis at a given quality.

namespace wq::audio {

// `pcm` has the channels and the rate of replacement_target(). Throws
// std::runtime_error if the original isn't a .wem or aoTuV doesn't encode
// the Vorbis format.
std::vector<std::uint8_t> encode_like(std::span<const std::uint8_t> original_wem, const Pcm& pcm);

// What a new .wem without an original can be: the range of Wwise's Vorbis.
constexpr int kMinWemSampleRate = 8000;
constexpr int kMaxWemSampleRate = 48000;
constexpr int kMinWemQuality = 0;
constexpr int kMaxWemQuality = 10;

// A .wem Vorbis as Wwise makes it with `quality` 0..10 of its Vorbis
// conversion settings (aoTuV at quality / 10, computed decoder memory for
// that setup, a seek table every 16384 frames). The sound is mono or stereo
// at 8000–48000 Hz. Throws std::invalid_argument for unsupported input.
std::vector<std::uint8_t> encode_wem(const Pcm& pcm, int quality);

// Any sound file the decoder reads (WAV, Ogg, FLAC, MP3...), converted to the
// original's channels and rate and encoded like it. `name` gives the format
// by its extension. A sound without markers gets the original's.
std::vector<std::uint8_t> convert_like(std::span<const std::uint8_t> original_wem, std::vector<std::uint8_t> sound,
                                       const std::string& name);

}  // namespace wq::audio
