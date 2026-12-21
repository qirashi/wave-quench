#pragma once

#include "core/bank_view.h"
#include "core/value_spec.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Curves of a bank: a property that follows a game parameter or a modulator
// (RTPC), and the distance curves of attenuations. Read once from the parsed
// bank and shared by the project export, and later by playback with game
// parameter values and by the sound controls.

namespace wq {

// AkCurveInterpolation: shape of the segment that starts at a point.
enum class CurveShape : std::uint8_t {
    Log3 = 0,
    Sine = 1,
    Log1 = 2,
    InvSCurve = 3,
    Linear = 4,
    SCurve = 5,
    Exp1 = 6,
    SineRecip = 7,
    Exp3 = 8,
    Constant = 9,
};

// AkCurveScaling: how a bank stores the Y values.
enum class CurveScaling : std::uint8_t {
    None = 0,
    Unsupported = 1,
    DB = 2,  // 10^(dB/20) - 1 below 0 dB, 1 - 10^(-dB/20) above
    Log = 3,  // log10 of the value (frequencies)
    DBToLin = 4,
};

// How the shape of a segment is chosen: from the shapes, as the authoring tool names them.
const ValueSpec& curve_shape_spec();

struct CurvePoint {
    double x = 0;
    double y = 0;  // in the units of the property: dB for dB curves
    CurveShape shape = CurveShape::Linear;
    // The fields of the point in the bank ("From", "To", "Interp"), edited
    // in place; nullptr when the curve isn't read from a list of points.
    const wwiser::Field* x_field = nullptr;
    const wwiser::Field* y_field = nullptr;
    const wwiser::Field* shape_field = nullptr;
};

// Points of a curve with Y already in property units.
struct Curve {
    CurveScaling scaling = CurveScaling::None;
    std::vector<CurvePoint> points;
    // The field that counts the points in the bank, where points are added
    // and removed (core/curve_edit.h); nullptr when not read from a list.
    const wwiser::Field* count = nullptr;
    std::uint32_t bank_version = 0;  // 0 for synthetic curves
};

// What drives an RTPC (AkRtpcType).
enum class RtpcSource : std::uint8_t {
    GameParameter = 0,
    MidiParameter = 1,
    Modulator = 2,
    Switch,
    State,
    Unknown,
};

// Decode the source using the bank version, not the numeric enum above.
RtpcSource read_rtpc_source(const NodeView& node);

// One RTPC of an audio object or bus.
struct Rtpc {
    std::int64_t control_id = 0;  // ID in the source type's namespace
    RtpcSource source = RtpcSource::GameParameter;
    std::int64_t param_id = 0;  // AkRTPC_ParameterID
    std::string param;          // its name in the bank's table: "Volume", "LPF"...
    std::int64_t accumulation = 0;  // raw AkRtpcAccum in the bank
    std::string accumulation_name;  // semantic mode from the versioned table
    std::int64_t curve_id = 0;
    Curve curve;
    std::size_t index = 0;  // place in the bank's list
};

// A switch group driven by a game parameter (global settings of Init.bnk):
// from each point on, the parameter selects its switch (0: none).
struct SwitchPoint {
    double x = 0;
    std::int64_t switch_id = 0;
    CurveShape shape = CurveShape::Constant;
};

struct SwitchOnParameter {
    std::int64_t group_id = 0;
    std::int64_t control_id = 0;
    RtpcSource source = RtpcSource::GameParameter;
    std::vector<SwitchPoint> points;
};

// What an obstruction or occlusion curve maps (eCurveXType / eCurveYType).
enum class ObsOccInput : std::uint8_t { Obstruction, Occlusion };
enum class ObsOccOutput : std::uint8_t { Volume, Lowpass, Highpass };

// A curve of the obstruction/occlusion settings of the project
// ("EnvSettingsChunk" of Init.bnk): the property against the obstruction or
// occlusion value 0..100. A disabled curve keeps its points.
struct ObsOccCurve {
    ObsOccInput input = ObsOccInput::Obstruction;
    ObsOccOutput output = ObsOccOutput::Volume;
    bool enabled = false;
    Curve curve;
};

// Name of an AkRTPC_ParameterID ("Volume", "LPF"...) in the tables of the
// bank `node` belongs to; "0x.." when the table has none.
std::string parameter_name(const NodeView& node, std::int64_t param_id);

// True when `node` belongs to an effect or source plugin parameter block.
bool is_plugin_sync_node(const wwiser::Node* node) noexcept;

// v146+ encodes the effect slot index (0..254) in the high byte of BypassFX.
std::optional<std::string> bypass_fx_parameter_name(const wwiser::Root& root, std::int64_t param_id);

// Y in property units (dB for dB curves). Silence is -200 dB.
double curve_y(double stored, CurveScaling scaling);

// The stored Y of a value in property units, the reverse of curve_y();
// nullopt if the scale can't keep it (a log of a value not above 0).
std::optional<double> curve_stored(double y, CurveScaling scaling);

// How far a segment of that shape has gone at `t` (0..1 of its length), from
// 0 to 1: Log3 and Exp3 are cubes, Log1 and Exp1 powers of 1.41, Sine and
// SineRecip a quarter sine, the S-curves half a cosine and its inverse; Constant stays at 0.
double curve_ratio(CurveShape shape, double t);
double curve_ratio(CurveShape shape, double t, std::uint32_t bank_version);

// Evaluate a segment in bank units and convert its Y to property units.
double curve_segment_value(const CurvePoint& from, const CurvePoint& to, double t, CurveScaling scaling,
                           std::uint32_t bank_version);

// Y of the curve at `x`, each segment by the shape of its first point; the
// ends hold outside. 0 without points.
double curve_value(const Curve& curve, double x);
double rtpc_curve_value(const Curve& curve, double x);

// The curve whose Y is the sum of both at every X (both in the same units):
// a point at each point of either; a segment keeps the shape of the curve
// that changes there, straight where both do.
Curve sum_curves(const Curve& a, const Curve& b);

// "eScaling" and the "pRTPCMgr" points of an RTPC or a CAkConversionTable.
Curve read_curve(const NodeView& table);

// RTPCs of an "InitialRTPC" object of an audio object or a bus.
std::vector<Rtpc> read_rtpcs(const NodeView& initial_rtpc);

// Filter accumulation in the Init bank's global settings.
std::optional<bool> read_maximum_filter_accumulation(const NodeView& global_settings);

// Switch groups on game parameters of a "GlobalSettingsChunk".
std::vector<SwitchOnParameter> read_switch_parameters(const NodeView& global_settings);

// Obstruction and occlusion curves of an "EnvSettingsChunk" (Init.bnk);
// the ones of later versions (diffraction, transmission) are left out.
std::vector<ObsOccCurve> read_obs_occ_curves(const NodeView& env_settings);

}  // namespace wq
