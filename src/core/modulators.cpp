#include "core/modulators.hpp"

#include <wwiser/hierarchy.hpp>

namespace wwtools {
namespace {

std::optional<ModulatorKind> modulator_kind(std::string_view type) {
    if (type == "CAkLFOModulator") {
        return ModulatorKind::Lfo;
    }
    if (type == "CAkEnvelopeModulator") {
        return ModulatorKind::Envelope;
    }
    if (type == "CAkTimeModulator") {
        return ModulatorKind::Time;
    }
    return std::nullopt;
}

}  // namespace

std::optional<Modulator> read_modulator(const wwiser::Object& obj) {
    const std::optional<ModulatorKind> kind = modulator_kind(obj.name());
    if (!kind) {
        return std::nullopt;
    }
    Modulator modulator;
    modulator.id = wwiser::Hierarchy::id(obj).value_or(0);
    modulator.kind = *kind;
    const NodeView values = NodeView(&obj).object("ModulatorInitialValues");
    modulator.props = bank_props(values);
    modulator.ranges = bank_ranges(values);
    modulator.rtpcs = read_rtpcs(values.object("InitialRTPC"));
    return modulator;
}

}  // namespace wwtools
