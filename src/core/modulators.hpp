#pragma once

#include "core/bank_view.hpp"
#include "core/rtpc.hpp"

#include <wwiser/node.hpp>

#include <cstdint>
#include <optional>
#include <vector>

// Modulators of a bank (CAkLFOModulator, CAkEnvelopeModulator,
// CAkTimeModulator): a value that changes on its own while a sound plays,
// used as the input of RTPC curves. Read for the project export, and later
// for playback.

namespace wwtools {

enum class ModulatorKind : std::uint8_t { Lfo, Envelope, Time };

struct Modulator {
    std::int64_t id = 0;
    ModulatorKind kind = ModulatorKind::Lfo;
    std::vector<BankProp> props;    // names of the bank's table: "Lfo_Depth", "Time_Duration"...
    std::vector<BankRange> ranges;  // randomizers
    std::vector<Rtpc> rtpcs;        // on modulator properties ("ModulatorLfoDepth"...)
};

// nullopt if `obj` is not a modulator.
std::optional<Modulator> read_modulator(const wwiser::Object& obj);

}  // namespace wwtools
