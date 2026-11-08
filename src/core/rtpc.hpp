#pragma once

#include "core/bank_view.hpp"

#include <cstdint>
#include <string>
#include <vector>

// Curves of a bank: a property that follows a game parameter or a modulator
// (RTPC), and the distance curves of attenuations. Read once from the parsed
// bank and shared by the project export, and later by playback with game
// parameter values and by the sound controls.

namespace wwtools {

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
    Log = 3,
    DBToLin = 4,
};

struct CurvePoint {
    double x = 0;
    double y = 0;  // in the units of the property: dB for dB curves
    CurveShape shape = CurveShape::Linear;
};

// Points of a curve with Y already in property units. Evaluating it between
// the points (for playback) needs the shape formulas checked against Wwise.
struct Curve {
    CurveScaling scaling = CurveScaling::None;
    std::vector<CurvePoint> points;
};

// What drives an RTPC (AkRtpcType).
enum class RtpcSource : std::uint8_t {
    GameParameter = 0,
    MidiParameter = 1,
    Modulator = 2,
};

// One RTPC of an audio object or bus.
struct Rtpc {
    std::int64_t control_id = 0;  // the game parameter or modulator
    RtpcSource source = RtpcSource::GameParameter;
    std::int64_t param_id = 0;  // AkRTPC_ParameterID
    std::string param;          // its name in the bank's table: "Volume", "LPF"...
    std::int64_t accumulation = 0;  // AkRtpcAccum: 1 exclusive, 2 additive...; 0 in old banks
    std::int64_t curve_id = 0;
    Curve curve;
};

// Y in property units (dB for dB curves). Silence is -200 dB, as in Wwise.
double curve_y(double stored, CurveScaling scaling);

// "eScaling" and the "pRTPCMgr" points of an RTPC or a CAkConversionTable.
Curve read_curve(const NodeView& table);

// RTPCs of an "InitialRTPC" object of an audio object or a bus.
std::vector<Rtpc> read_rtpcs(const NodeView& initial_rtpc);

}  // namespace wwtools
