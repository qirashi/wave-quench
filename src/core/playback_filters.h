#pragma once

#include "core/rtpc.h"

#include <cstdint>
#include <vector>

namespace wq {

// Wwise Parametric EQ's FilterTypeBand values.
enum class EqFilterType : std::uint8_t { Lowpass, Highpass, Bandpass, Notch, LowShelf, HighShelf, Peaking };

struct EqBand {
    EqFilterType type;
    double frequency;  // Hz
    double q;
    double gain_db;

    bool operator==(const EqBand&) const = default;
};

struct PlaybackPassFilter {
    double amount = 0;  // Wwise units, 0..100 after adding the curves
    Curve states;       // X in seconds of the mix
    Curve clip;
};

struct PlaybackFilters {
    PlaybackPassFilter lowpass;
    PlaybackPassFilter highpass;
    std::vector<EqBand> eq;
};

}  // namespace wq
