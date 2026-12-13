#pragma once

#include "core/value_spec.h"
#include "i18n/texts.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

// Every setting of an audio object or a bus, and of a modulator, described
// once: where the property editor shows it, what it is called there, which
// values the authoring tool allows and how the project export writes it. The property
// editor (core/object_params.h), its labels and the export
// (project/property_rules.h) read this table; values that need logic (loop
// count, attenuation, the 2D panner) are handled by the export itself.

namespace wq {

enum class ParamGroup : std::uint8_t {
    Main,          // volume, pitch, filters, loops
    Conversion,    // make-up gain, codec
    Streaming,     // where the .wem is, prefetch, look-ahead
    Optimization,  // priority, virtual voices, instance limit
    Routing,       // output bus, aux sends, effects
    Positioning,
    Midi,
    Other,
};

// Type of a property in the project (.wwu). Real32: properties of plugins
// (Silence length, Vorbis quality); String: names (custom cues of music
// transitions).
enum class PropType : std::uint8_t { Bool, Int16, Int32, Uint32, Real32, Real64, String, Int64 };

// Kind of object a default belongs to: some defaults differ for buses.
enum class PropOwner : std::uint8_t { Audio, Bus };

// Where the bank keeps the value.
enum class PropSource : std::uint8_t {
    Bundle,  // an AkPropID of an AkPropBundle ("Volume")
    Field,   // a field of the object ("bKillNewest")
};

// The objects that show a property the bank leaves out, with its default.
// Always: every object of the table (audio objects and buses, or modulators).
enum class Shown : std::uint8_t { InBank, Always, Nodes, Sounds, Lfo, Envelope, Time };

// How the project export uses the entry.
enum class PropExport : std::uint8_t {
    None,       // not by this table
    Property,   // the value is written as the project property; RTPCs and states drive it
    Parameter,  // only RTPCs and states drive it
};

struct ProjectProperty {
    std::string_view name;  // in .wwu
    PropType type = PropType::Real64;
    bool linked = false;  // written as <ValueList> (per platform)
};

struct PropertyInfo {
    std::string_view name;  // the AkPropID up to v145 or the field
    ParamGroup group = ParamGroup::Other;
    PropSource source = PropSource::Bundle;
    std::optional<i18n::Text> label;  // the bank's name if none
    Shown shown = Shown::InBank;
    double audio_default = 0;  // the authoring tool's; the export leaves equal values out
    double bus_default = 0;
    ValueSpec edit;
    bool repeated = false;  // every field of the name, numbered (auxID 1-4)
    PropExport exported = PropExport::None;
    ProjectProperty project;
    std::string_view rtpc_name;  // of a modulator property in RTPCs ("ModulatorLfoDepth"); empty for others
    bool integer = false;        // a number the bundle keeps as an integer (counts, milliseconds, ids)
    bool ranged = false;         // the authoring tool gives it a randomizer range

    constexpr double default_for(PropOwner owner) const noexcept {
        return owner == PropOwner::Bus ? bus_default : audio_default;
    }
    // How the AkPropValue of the bundle keeps it: an integer for the named
    // values, flags, buses and the numbers marked so, else a float.
    constexpr bool stored_as_integer() const noexcept { return integer || edit.editor != Editor::Number; }
};

// In the order of the property editor.
std::span<const PropertyInfo> property_table() noexcept;

// The entry of a bank name, the v146+ AkPropID names too; nullptr if none.
const PropertyInfo* property_info(std::string_view bank_name) noexcept;

// The properties of modulators (AkModulatorPropID), in the order of the property editor.
std::span<const PropertyInfo> modulator_property_table() noexcept;

// The entry of a modulator property ("Lfo_Depth"); nullptr if none.
const PropertyInfo* modulator_property_info(std::string_view bank_name) noexcept;

// The modulator property an RTPC on a modulator drives ("ModulatorLfoDepth"); nullptr if none.
const PropertyInfo* modulator_parameter_info(std::string_view rtpc_param) noexcept;

// The name up to v145 of a v146+ AkPropID ("Positioning_CenterPercent" is
// "CenterPCT"); the same name if it didn't change.
std::string_view older_property_name(std::string_view name) noexcept;

}  // namespace wq
