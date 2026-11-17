#pragma once

#include "audio/pcm.h"
#include "core/rtpc.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Several sounds mixed into one, as they would sound together: each at its
// start, volume and pitch (a faster or slower play, as the engine does it), its
// loops, fades and volume curve. Stereo, 48 kHz. A .wem several voices play
// at one pitch is decoded once; the .wem are decoded on all cores.

namespace wq::audio {

struct MixVoice {
    std::vector<std::uint8_t> bytes;
    std::string name;  // "123.wem": the decoder knows the format by it
    double start = 0;  // seconds
    double volume_db = 0;
    double pitch_cents = 0;
    double offset = 0;  // seconds into the first play, at its pitch
    int plays = 1;
    double fade_in = 0;
    double fade_out = 0;        // before the end
    CurveShape fade_in_shape = CurveShape::Linear;
    CurveShape fade_out_shape = CurveShape::Linear;
    std::optional<double> end;  // cut here, seconds from the start of the mix
    Curve volume;               // dB by seconds of the mix; none: 0 dB
};

struct Mix {
    Pcm pcm;
    std::vector<std::string> errors;  // voices that couldn't be decoded, left out
};

constexpr int kMixRate = 48000;

Mix mix_voices(const std::vector<MixVoice>& voices);

}  // namespace wq::audio
