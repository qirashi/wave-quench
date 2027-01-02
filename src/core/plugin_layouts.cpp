#include "core/plugin_layouts.h"

#include "core/reflect.h"
#include "core/soundseed_air.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace wq {
namespace {

constexpr ValueSpec number() noexcept {
    return {};
}

constexpr ValueSpec number(double min, double max) noexcept {
    return {Editor::Number, ValueRange{min, max}};
}

constexpr ValueSpec flag(std::int64_t on = 1) noexcept {
    return {Editor::Flag, std::nullopt, {}, on};
}

constexpr ValueSpec choice(std::span<const Choice> choices) noexcept {
    return {Editor::Choice, std::nullopt, choices};
}

// Named values of plugin properties, as the authoring tool shows them.
constexpr Choice kMeterModeChoices[] = {
    {0, "Peak"},
    {1, "RMS"},
};

constexpr Choice kMeterScopeChoices[] = {
    {0, "Global"},
    {1, "Game Object"},
};

constexpr Choice kFilterTypeBandChoices[] = {
    {0, "Low Pass"},  {1, "High Pass"},  {2, "Band Pass"}, {3, "Notch"},
    {4, "Low Shelf"}, {5, "High Shelf"}, {6, "Peaking"},
};

constexpr Choice kLeftInputTypeChoices[] = {
    {0, "Left"},
    {1, "Center"},
    {2, "Left+Center"},
    {3, "None"},
};

constexpr Choice kRightInputTypeChoices[] = {
    {0, "Right"},
    {1, "Center"},
    {2, "Right+Center"},
    {3, "None"},
};

constexpr Choice kFilterTypeChoices[] = {
    {0, "None"},     {1, "Low Shelf"}, {2, "Peaking"},   {3, "High Shelf"},
    {4, "Low Pass"}, {5, "High Pass"}, {6, "Band Pass"}, {7, "Notch"},
};

constexpr Choice kFilterInsertPosChoices[] = {
    {0, "Off"},
    {1, "ER only"},
    {2, "Reverb only"},
    {3, "ER + Reverb"},
};

constexpr Choice kFilterCurveChoices[] = {
    {0, "Low shelf"},
    {1, "Peaking"},
    {2, "High shelf"},
};

constexpr Choice kModWaveformChoices[] = {
    {0, "Sine"}, {1, "Triangle"}, {2, "Square"}, {3, "Saw up"}, {4, "Saw down"},
};

constexpr Choice kModPhaseModeChoices[] = {
    {0, "Left-Right"},
    {1, "Front-Rear"},
    {2, "Circular"},
    {3, "Random"},
};

constexpr Choice kNumberOfDelaysChoices[] = {
    {4, "Favor performance"},
    {8, "Balance quality and performance"},
    {12, "Favor quality"},
    {16, "Maximize quality"},
};

constexpr Choice kDelayLengthsModeChoices[] = {
    {0, "Default delay lengths"},
    {1, "Custom delay lengths"},
};

constexpr Choice kPreEQBandFilterTypeChoices[] = {
    {0, "Low Shelf"}, {1, "Peaking"},   {2, "High Shelf"}, {3, "Low Pass"},
    {4, "High Pass"}, {5, "Band Pass"}, {6, "Notch"},
};

constexpr Choice kDistortionTypeChoices[] = {
    {0, "None"}, {1, "Overdrive"}, {2, "Heavy"}, {3, "Fuzz"}, {4, "Clip"},
};

constexpr Choice kInputChoices[] = {
    {0, "As Input"}, {1, "Mono-Center"}, {2, "Stereo"}, {3, "L-R-C"}, {4, "L-R-LS-RS"}, {5, "L-R-C-LS-RS"},
};

constexpr Choice kInputChoices2[] = {
    {0, "As Input"},  {1, "Mono-Center"}, {2, "Stereo"},    {3, "L-R-C"},
    {4, "L-R-LS-RS"}, {5, "L-R-C-LS-RS"}, {6, "Left Only"},
};

constexpr Choice kFiltersLPFSlopeChoices[] = {
    {0, "12 dB/oct"},
    {1, "24 dB/oct"},
};

constexpr Choice kDistortionModeChoices[] = {
    {0, "Sat1"}, {1, "Sat2"}, {2, "Fuzz"}, {3, "LoFi"}, {4, "Soft"},
    {5, "Stun"}, {6, "Ouch"}, {7, "Hard"}, {8, "Nuke"}, {9, "Clip"},
};

constexpr Choice kEQFilterTypeChoices[] = {
    {0, "HPF"},
    {1, "EQ"},
    {2, "LPF"},
};

constexpr Choice kLoFiBitDepthTypeChoices[] = {
    {0, "Off"}, {1, "16"}, {2, "15"}, {3, "14"}, {4, "13"}, {5, "12"}, {6, "11"}, {7, "10"},
    {8, "9"},   {9, "8"},  {10, "7"}, {11, "6"}, {12, "5"}, {13, "4"}, {14, "3"}, {15, "2"},
};

constexpr Choice kLoFiDownSampleIndexChoices[] = {
    {0, "Off"},   {1, "24000"}, {2, "16000"}, {3, "12000"}, {4, "9600"},  {5, "8000"},  {6, "6857"},
    {7, "6000"},  {8, "5333"},  {9, "4800"},  {10, "4364"}, {11, "4000"}, {12, "3692"}, {13, "3424"},
    {14, "3200"}, {15, "3000"}, {16, "2824"}, {17, "2667"}, {18, "2526"}, {19, "2400"}, {20, "2286"},
    {21, "2182"}, {22, "2087"}, {23, "2000"}, {24, "1920"}, {25, "1846"}, {26, "1778"}, {27, "1714"},
    {28, "1655"}, {29, "1600"}, {30, "1548"}, {31, "1500"}, {32, "1455"},
};

constexpr Choice kAlgoTypeSelectChoices[] = {
    {0, "Reverb"},
    {1, "Filter"},
};

constexpr Choice kModeChoices[] = {
    {0, "Clean"}, {1, "Soft"}, {2, "Smart"}, {3, "Dynamic"}, {4, "Loud"}, {5, "Crush"},
};

constexpr Choice kDistortionBandTypeChoices[] = {
    {0, "None"},
    {1, "Amp Drainer"},
    {2, "Amperical"},
    {3, "Distropia"},
    {4, "Harmonic Control"},
    {5, "Mirror Overdrive"},
    {6, "Smooth Overdrive"},
    {7, "Straight Fuzz"},
    {8, "Ten Inch Spike"},
    {9, "Tube Drainer"},
    {10, "Smooth Fuzz"},
    {11, "Nasty Boy"},
    {12, "Wrecktifier"},
    {13, "Hard Limits"},
    {14, "Positive Fuzz"},
    {15, "Negative Fuzz"},
    {16, "Crungey Grunch"},
    {17, "Crunchy Grunge"},
    {18, "Clip Control"},
    {19, "Delicate Harmonics"},
    {20, "Squealer"},
    {21, "Hot Tin Roof"},
    {22, "Blues Driver"},
    {23, "Double Stages"},
    {24, "Gentle Push"},
    {25, "Slight Twist"},
    {26, "Cold Solder"},
    {27, "Little Popper"},
    {28, "Radio Contact"},
    {29, "Elastic Trash"},
    {30, "Tape Saturation"},
    {31, "Push Pull"},
    {32, "Mild Excitement"},
    {33, "Garage Fuzz"},
    {34, "Bit Wrench"},
    {35, "Cheap Digital"},
    {36, "Bit Aliasing"},
    {37, "Cracked Actor"},
    {38, "Cracked Actress"},
    {39, "Rubber Hammer"},
    {40, "Faulty Transistor"},
    {41, "Bad Breakup"},
    {42, "Citrus Pulp"},
    {43, "Acid Fuzz"},
    {44, "Uncontrolled Static"},
    {45, "Stomper"},
    {46, "Iron Fuzz"},
    {47, "Noise Art"},
};

constexpr Choice kChannelMaskChoices[] = {
    {4, "Mono"},
    {8, "LFE"},
};

constexpr Choice kSweepFreqTypeChoices[] = {
    {0, "Linear"},
    {1, "Logarithmic"},
};

constexpr Choice kWaveTypeChoices[] = {
    {0, "Sine"}, {1, "Triangular"}, {2, "Square"}, {3, "Sawtooth"}, {4, "White noise"}, {5, "Pink noise"},
};

constexpr Choice kDurModeChoices[] = {
    {0, "Fixed Duration"},
    {1, "Envelope"},
};

constexpr Choice kFrequencyModeChoices[] = {
    {0, "Base Frequency"},
    {1, "MIDI Note"},
};

constexpr Choice kOperationModeChoices[] = {
    {0, "Mix"},
    {1, "Ring"},
};

constexpr Choice kNoiseShapeChoices[] = {
    {0, "White Noise"},
    {1, "Pink Noise"},
    {2, "Red Noise"},
    {3, "Purple Noise"},
};

constexpr Choice kOscWaveformChoices[] = {
    {0, "Sine"},
    {1, "Triangle"},
    {2, "Square"},
    {3, "Sawtooth"},
};

// ---- Effects built with the authoring tool 2019.2.9, one property changed at a time

// Gain: 8 bytes.
constexpr PluginParam kGain[] = {
    {"FullBandGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "Full Band Gain", "Gain", number(-96.3, 24)},
    {"LFEGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 1, "LFE Gain", "Gain", number(-96.3, 24)},
};

// Meter: 27 bytes.
constexpr PluginParam kMeter[] = {
    {"AttackTime", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "Attack Time", "Dynamics", number(0, 10)},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 1, "Release Time", "Dynamics", number(0, 10)},
    {"Min", ParamKind::Real, ParamEncoding::F32, -48.0f, 4, "Min", "Output Game Parameter", number(-96.3, 0)},
    {"Max", ParamKind::Real, ParamEncoding::F32, 0.0f, 5, "Max", "Output Game Parameter", number(-96.3, 12)},
    {"Hold", ParamKind::Real, ParamEncoding::F32, 0.0f, 6, "Hold", "Dynamics", number(0, 10)},
    {"MeterMode", ParamKind::Int, ParamEncoding::U8, 0.0f, 2, "Mode", "", choice(kMeterModeChoices)},
    {"MeterScope", ParamKind::Int, ParamEncoding::U8, 0.0f, 8, "RTPC Scope", "", choice(kMeterScopeChoices)},
    {"ApplyDownstreamVolume", ParamKind::Bool, ParamEncoding::U8, 0.0f, 7, "Apply Downstream Volume", "", flag()},
    {"", ParamKind::GameParameter, ParamEncoding::U32, 0.0f, -1, "", "",
     number()},  // output game parameter (PluginData)
};

// Parametric EQ: 56 bytes.
constexpr PluginParam kParametricEQ[] = {
    {"FilterTypeBand1", ParamKind::Int, ParamEncoding::U32, 4.0f, 0, "Band 1 Filter Type", "Band 1",
     choice(kFilterTypeBandChoices)},
    {"GainBand1", ParamKind::Real, ParamEncoding::F32, 0.0f, 1, "Band 1 Gain", "Band 1", number(-24, 24)},
    {"FrequencyBand1", ParamKind::Real, ParamEncoding::F32, 100.0f, 2, "Band 1 Frequency", "Band 1", number(20, 20000)},
    {"QFactorBand1", ParamKind::Real, ParamEncoding::F32, 1.0f, 3, "Band 1 Quality Factor", "Band 1", number(0.5, 100)},
    {"OnOffBand1", ParamKind::Bool, ParamEncoding::U8, 1.0f, 4, "Band 1 Enable", "Band 1", flag()},
    {"FilterTypeBand2", ParamKind::Int, ParamEncoding::U32, 6.0f, 5, "Band 2 Filter Type", "Band 2",
     choice(kFilterTypeBandChoices)},
    {"GainBand2", ParamKind::Real, ParamEncoding::F32, 0.0f, 6, "Band 2 Gain", "Band 2", number(-24, 24)},
    {"FrequencyBand2", ParamKind::Real, ParamEncoding::F32, 1000.0f, 7, "Band 2 Frequency", "Band 2",
     number(20, 20000)},
    {"QFactorBand2", ParamKind::Real, ParamEncoding::F32, 1.0f, 8, "Band 2 Quality Factor", "Band 2", number(0.5, 100)},
    {"OnOffBand2", ParamKind::Bool, ParamEncoding::U8, 1.0f, 9, "Band 2 Enable", "Band 2", flag()},
    {"FilterTypeBand3", ParamKind::Int, ParamEncoding::U32, 5.0f, 10, "Band 3 Filter Type", "Band 3",
     choice(kFilterTypeBandChoices)},
    {"GainBand3", ParamKind::Real, ParamEncoding::F32, 0.0f, 11, "Band 3 Gain", "Band 3", number(-24, 24)},
    {"FrequencyBand3", ParamKind::Real, ParamEncoding::F32, 12000.0f, 12, "Band 3 Frequency", "Band 3",
     number(20, 20000)},
    {"QFactorBand3", ParamKind::Real, ParamEncoding::F32, 1.0f, 13, "Band 3 Quality Factor", "Band 3",
     number(0.5, 100)},
    {"OnOffBand3", ParamKind::Bool, ParamEncoding::U8, 1.0f, 14, "Band 3 Enable", "Band 3", flag()},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 15, "Output Gain", "", number(-24, 24)},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 16, "Process LFE", "", flag()},
};

// Stereo Delay: 62 bytes.
constexpr PluginParam kStereoDelay[] = {
    {"LeftInputType", ParamKind::Int, ParamEncoding::U32, 0.0f, 9, "Left Input Type", "Left",
     choice(kLeftInputTypeChoices)},
    {"LeftDelayTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 10, "Left Delay Time", "Left", number(0.03, 2)},
    {"LeftFeedback", ParamKind::Real, ParamEncoding::F32, -12.0f, 11, "Left Feedback", "Left", number(-48, 0)},
    {"LeftCrossfeed", ParamKind::Real, ParamEncoding::F32, -12.0f, 12, "Left Crossfeed", "Left", number(-48, 0)},
    {"RightInputType", ParamKind::Int, ParamEncoding::U32, 0.0f, 13, "Right Input Type", "Right",
     choice(kRightInputTypeChoices)},
    {"RightDelayTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 14, "Right Delay Time", "Right", number(0.03, 2)},
    {"RightFeedback", ParamKind::Real, ParamEncoding::F32, -12.0f, 15, "Right Feedback", "Right", number(-48, 0)},
    {"RightCrossfeed", ParamKind::Real, ParamEncoding::F32, -12.0f, 16, "Right Crossfeed", "Right", number(-48, 0)},
    {"FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 5, "Filter Type", "Filter", choice(kFilterTypeChoices)},
    {"FilterGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 6, "Filter Gain", "Filter", number(-24, 24)},
    {"FilterFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 7, "Filter Frequency", "Filter",
     number(20, 20000)},
    {"FilterQFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 8, "Filter Q Factor", "Filter", number(0.1, 20)},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 2, "Dry Level", "Output", number(-96, 24)},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 3, "Wet Level", "Output", number(-96, 24)},
    {"FrontRearBalance", ParamKind::Real, ParamEncoding::F32, -100.0f, 4, "Front/Rear Balance", "Output",
     number(-100, 100)},
    {"EnableFeedback", ParamKind::Bool, ParamEncoding::U8, 0.0f, 1, "Enable Feedback", "", flag()},
    {"EnableCrossFeed", ParamKind::Bool, ParamEncoding::U8, 0.0f, 0, "Enable Crossfeed", "", flag()},
};

// RoomVerb: 186 bytes.
constexpr PluginParam kRoomVerb[] = {
    {"DecayTime", ParamKind::Real, ParamEncoding::F32, 1.2f, 10, "Decay Time", "Reverb", number(0.2, 10)},
    {"HFDamping", ParamKind::Real, ParamEncoding::F32, 2.25f, 11, "HF Damping", "Reverb", number(0.5, 10)},
    {"Diffusion", ParamKind::Real, ParamEncoding::F32, 100.0f, 15, "Diffusion", "Reverb", number(0, 100)},
    {"StereoWidth", ParamKind::Real, ParamEncoding::F32, 180.0f, 16, "Stereo Width", "Reverb", number(0, 180)},
    {"Filter1Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 23, "Filter Band 1 Gain", "Tone/Filter/Band 1",
     number(-32, 32)},
    {"Filter1Freq", ParamKind::Real, ParamEncoding::F32, 100.0f, 24, "Filter Band 1 Frequency", "Tone/Filter/Band 1",
     number(20, 20000)},
    {"Filter1Q", ParamKind::Real, ParamEncoding::F32, 1.0f, 25, "Filter Band 1 Q", "Tone/Filter/Band 1",
     number(0.1, 10)},
    {"Filter2Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 28, "Filter Band 2 Gain", "Tone/Filter/Band 2",
     number(-32, 32)},
    {"Filter2Freq", ParamKind::Real, ParamEncoding::F32, 1000.0f, 29, "Filter Band 2 Frequency", "Tone/Filter/Band 2",
     number(20, 20000)},
    {"Filter2Q", ParamKind::Real, ParamEncoding::F32, 1.0f, 30, "Filter Band 2 Q", "Tone/Filter/Band 2",
     number(0.1, 10)},
    {"Filter3Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 33, "Filter Band 3 Gain", "Tone/Filter/Band 3",
     number(-32, 32)},
    {"Filter3Freq", ParamKind::Real, ParamEncoding::F32, 10000.0f, 34, "Filter Band 3 Frequency", "Tone/Filter/Band 3",
     number(20, 20000)},
    {"Filter3Q", ParamKind::Real, ParamEncoding::F32, 1.0f, 35, "Filter Band 3 Q", "Tone/Filter/Band 3",
     number(0.1, 10)},
    {"FrontLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 50, "Front Level", "Reverb levels", number(-96.3, 0)},
    {"RearLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 51, "Rear Level", "Reverb levels", number(-96.3, 0)},
    {"CenterLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 52, "Center Level", "Reverb levels", number(-96.3, 0)},
    {"LFELevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 53, "LFE Level", "Reverb levels", number(-96.3, 0)},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 60, "Dry Level", "Output levels", number(-96.3, 0)},
    {"ERLevel", ParamKind::Real, ParamEncoding::F32, -20.0f, 61, "ER Level", "Output levels", number(-96.3, 0)},
    {"ReverbLevel", ParamKind::Real, ParamEncoding::F32, -20.0f, 62, "Reverb Level", "Output levels", number(-96.3, 0)},
    {"EnableEarlyReflections", ParamKind::Bool, ParamEncoding::U8, 1.0f, 4, "Enable Early Reflections",
     "Early Reflections", flag()},
    {"ERPattern", ParamKind::Int, ParamEncoding::U32, 23.0f, 0, "", "Early Reflections", number(0, 30)},
    {"PreDelay", ParamKind::Real, ParamEncoding::F32, 25.0f, 1, "Pre Delay", "Reverb", number(0, 1000)},
    {"RoomSize", ParamKind::Real, ParamEncoding::F32, 0.0f, 2, "ER Room Size", "Early Reflections", number(-100, 100)},
    {"ERFrontBackDelay", ParamKind::Real, ParamEncoding::F32, 0.0f, 3, "ER Rear Delay", "Early Reflections",
     number(0, 100)},
    {"Density", ParamKind::Real, ParamEncoding::F32, 80.0f, 12, "Density", "Reverb", number(0, 100)},
    {"RoomShape", ParamKind::Real, ParamEncoding::F32, 100.0f, 13, "Room Shape", "Reverb", number(0, 100)},
    {"Quality", ParamKind::Int, ParamEncoding::U32, 8.0f, 14, "Quality", "Reverb", number(2, 16)},
    {"EnableToneControls", ParamKind::Bool, ParamEncoding::U8, 0.0f, 20, "Enable Tone", "Tone", flag()},
    {"Filter1InsertPos", ParamKind::Int, ParamEncoding::U32, 3.0f, 21, "Filter Band 1 Insert", "Tone/Filter/Band 1",
     choice(kFilterInsertPosChoices)},
    {"Filter1Curve", ParamKind::Int, ParamEncoding::U32, 0.0f, 22, "Filter Band 1 Curve", "Tone/Filter/Band 1",
     choice(kFilterCurveChoices)},
    {"Filter2InsertPos", ParamKind::Int, ParamEncoding::U32, 3.0f, 26, "Filter Band 2 Insert", "Tone/Filter/Band 2",
     choice(kFilterInsertPosChoices)},
    {"Filter2Curve", ParamKind::Int, ParamEncoding::U32, 1.0f, 27, "Filter Band 2 Curve", "Tone/Filter/Band 2",
     choice(kFilterCurveChoices)},
    {"Filter3InsertPos", ParamKind::Int, ParamEncoding::U32, 3.0f, 31, "Filter Band 3 Insert", "Tone/Filter/Band 3",
     choice(kFilterInsertPosChoices)},
    {"Filter3Curve", ParamKind::Int, ParamEncoding::U32, 2.0f, 32, "Filter Band 3 Curve", "Tone/Filter/Band 3",
     choice(kFilterCurveChoices)},
    {"InputCenterLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 40, "Center Input Level", "Input levels",
     number(-96.3, 0)},
    {"InputLFELevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 41, "LFE Input Level", "Input levels",
     number(-96.3, 0)},
    {"DensityDelayMin", ParamKind::Real, ParamEncoding::F32, 8.0f, 100, "", "", number()},
    {"DensityDelayMax", ParamKind::Real, ParamEncoding::F32, 50.0f, 101, "", "", number()},
    {"DensityDelayRdmPerc", ParamKind::Real, ParamEncoding::F32, 2.0f, 102, "", "", number()},
    {"RoomShapeMin", ParamKind::Real, ParamEncoding::F32, 0.1f, 103, "", "", number()},
    {"RoomShapeMax", ParamKind::Real, ParamEncoding::F32, 0.8f, 104, "", "", number()},
    {"DiffusionDelayScalePerc", ParamKind::Real, ParamEncoding::F32, 66.0f, 105, "", "", number()},
    {"DiffusionDelayMax", ParamKind::Real, ParamEncoding::F32, 15.0f, 106, "", "", number()},
    {"DiffusionDelayRdmPerc", ParamKind::Real, ParamEncoding::F32, 5.0f, 107, "", "", number()},
    {"DCFilterCutFreq", ParamKind::Real, ParamEncoding::F32, 40.0f, 108, "", "", number()},
    {"ReverbUnitInputDelay", ParamKind::Real, ParamEncoding::F32, 100.0f, 109, "", "", number()},
    {"ReverbUnitInputDelayRmdPerc", ParamKind::Real, ParamEncoding::F32, 50.0f, 110, "", "", number()},
};

// Flanger: 59 bytes.
constexpr PluginParam kFlanger[] = {
    {"DelayTime", ParamKind::Real, ParamEncoding::F32, 5.0f, 0, "Delay Time", "Delay", number(0.2, 100)},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, 1.0f, 5, "Blend", "Color", number(0, 1)},
    {"FeedForwardLevel", ParamKind::Real, ParamEncoding::F32, 1.0f, 6, "Feedforward", "Color", number(-1, 1)},
    {"FeedBackLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 7, "Feedback", "Color", number(-1, 1)},
    {"ModDepth", ParamKind::Real, ParamEncoding::F32, 50.0f, 10, "LFO Depth", "LFO", number(0, 100)},
    {"ModFrequency", ParamKind::Real, ParamEncoding::F32, 1.0f, 9, "LFO Frequency", "LFO", number(0.002, 20)},
    {"ModWaveform", ParamKind::Int, ParamEncoding::U32, 0.0f, 8, "LFO Waveform", "LFO", choice(kModWaveformChoices)},
    {"ModSmoothing", ParamKind::Real, ParamEncoding::F32, 0.0f, 18, "LFO Smoothing", "LFO", number(0, 100)},
    {"ModPWM", ParamKind::Real, ParamEncoding::F32, 50.0f, 19, "LFO PWM", "LFO", number(0, 100)},
    {"ModPhaseOffset", ParamKind::Real, ParamEncoding::F32, 0.0f, 20, "LFO Phase Offset", "LFO/Initial Phase",
     number(-180, 180)},
    {"ModPhaseMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 21, "LFO Spread Mode", "LFO/Initial Phase",
     choice(kModPhaseModeChoices)},
    {"ModPhaseSpread", ParamKind::Real, ParamEncoding::F32, 0.0f, 22, "LFO Phase Spread", "LFO/Initial Phase",
     number(0, 180)},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 16, "Output Gain", "Output", number(-24, 24)},
    {"WetDryMix", ParamKind::Real, ParamEncoding::F32, 100.0f, 1, "Wet/Dry Mix", "Output", number(0, 100)},
    {"EnableLFO", ParamKind::Bool, ParamEncoding::U8, 1.0f, 14, "LFO Enable", "LFO", flag()},
    {"ProcessCenter", ParamKind::Bool, ParamEncoding::U8, 0.0f, 17, "Process Center", "Output", flag()},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 0.0f, 2, "Process LFE", "Output", flag()},
};

// Compressor: 22 bytes.
constexpr PluginParam kCompressor[] = {
    {"Threshold", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "Threshold", "Dynamics", number(-96.3, 0)},
    {"Ratio", ParamKind::Real, ParamEncoding::F32, 1.5f, 1, "Ratio", "Dynamics", number(1, 50)},
    {"AttackTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 2, "Attack Time", "Dynamics", number(0, 2)},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 3, "Release Time", "Dynamics", number(0, 2)},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Output Gain", "", number(-24, 24)},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 5, "Process LFE", "", flag()},
    {"ChannelLink", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6, "Channel Link", "", flag()},
};

// Peak Limiter: 22 bytes.
constexpr PluginParam kPeakLimiter[] = {
    {"Threshold", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "Threshold", "Dynamics", number(-96.3, 0)},
    {"Ratio", ParamKind::Real, ParamEncoding::F32, 10.0f, 1, "Ratio", "Dynamics", number(1, 50)},
    {"LookAhead", ParamKind::Real, ParamEncoding::F32, 0.01f, 2, "Look Ahead Time", "Dynamics", number(0.001, 0.02)},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 3, "Release Time", "Dynamics", number(0.001, 0.5)},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Output Gain", "", number(-24, 24)},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 5, "Process LFE", "", flag()},
    {"ChannelLink", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6, "Channel Link", "", flag()},
};

// Tremolo: 38 bytes.
constexpr PluginParam kTremolo[] = {
    {"ModDepth", ParamKind::Real, ParamEncoding::F32, 100.0f, 1, "LFO Depth", "LFO", number(0, 100)},
    {"ModFrequency", ParamKind::Real, ParamEncoding::F32, 1.0f, 2, "LFO Frequency", "LFO", number(0.02, 20000)},
    {"ModWaveform", ParamKind::Int, ParamEncoding::U32, 0.0f, 3, "LFO Waveform", "LFO", choice(kModWaveformChoices)},
    {"ModSmoothing", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "LFO Smoothing", "LFO", number(0, 100)},
    {"ModPWM", ParamKind::Real, ParamEncoding::F32, 50.0f, 5, "LFO PWM", "LFO", number(0, 100)},
    {"ModPhaseOffset", ParamKind::Real, ParamEncoding::F32, 0.0f, 6, "LFO Phase Offset", "LFO/Initial Phase",
     number(-180, 180)},
    {"ModPhaseMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 7, "LFO Spread Mode", "LFO/Initial Phase",
     choice(kModPhaseModeChoices)},
    {"ModPhaseSpread", ParamKind::Real, ParamEncoding::F32, 0.0f, 8, "LFO Phase Spread", "LFO/Initial Phase",
     number(0, 180)},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 9, "Output Gain", "Output", number(-24, 24)},
    {"ProcessCenter", ParamKind::Bool, ParamEncoding::U8, 1.0f, 10, "Process Center", "Output", flag()},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 11, "Process LFE", "Output", flag()},
};

// Delay: 18 bytes.
constexpr PluginParam kDelay[] = {
    {"DelayTime", ParamKind::Real, ParamEncoding::F32, 0.5f, 0, "Delay Time", "Delay", number(0.001, 1)},
    {"Feedback", ParamKind::Real, ParamEncoding::F32, 15.0f, 1, "Feedback", "Feedback", number(0, 100)},
    {"WetDryMix", ParamKind::Real, ParamEncoding::F32, 25.0f, 2, "Wet/Dry Mix", "Output", number(0, 100)},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 3, "Output Level", "Output", number(-96.3, 0)},
    {"FeedbackEnabled", ParamKind::Bool, ParamEncoding::U8, 1.0f, 4, "Feedback Enable", "Feedback", flag()},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 5, "Process LFE", "Output", flag()},
};

// Expander: 22 bytes.
constexpr PluginParam kExpander[] = {
    {"Threshold", ParamKind::Real, ParamEncoding::F32, -40.0f, 0, "Threshold", "Dynamics", number(-96.3, 0)},
    {"Ratio", ParamKind::Real, ParamEncoding::F32, 3.0f, 1, "Ratio", "Dynamics", number(1, 50)},
    {"AttackTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 2, "Attack Time", "Dynamics", number(0, 2)},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.01f, 3, "Release Time", "Dynamics", number(0, 2)},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Output Gain", "", number(-24, 24)},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 5, "Process LFE", "", flag()},
    {"ChannelLink", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6, "Channel Link", "", flag()},
};

// Matrix Reverb: 29-byte prefix, plus one f32 DelayTime per enabled delay line
// in custom mode. Verified with Wwise 2019.2.14 and 2023.1.4 banks.
constexpr PluginParam kMatrixReverb[] = {
    {"ReverbTime", ParamKind::Real, ParamEncoding::F32, 4.0f, 0, "Reverb Time", "", number(0.1, 10)},
    {"HFRatio", ParamKind::Real, ParamEncoding::F32, 2.0f, 1, "HF Ratio", "", number(0.5, 10)},
    {"NumberOfDelays", ParamKind::Int, ParamEncoding::U32, 8.0f, 2, "Quality vs. Performance", "",
     choice(kNumberOfDelaysChoices)},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 3, "Dry Level", "", number(-96.3, 0)},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, -35.0f, 4, "Wet Level", "", number(-96.3, 0)},
    {"PreDelay", ParamKind::Real, ParamEncoding::F32, 0.0f, 5, "Pre-delay", "", number(0, 1)},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6, "Process LFE", "", flag()},
    {"DelayLengthsMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 7, "Delay Lengths Mode", "Delay Lengths",
     choice(kDelayLengthsModeChoices)},
};

constexpr PluginParam kMatrixDelayTimes[] = {
    {"DelayTime1", ParamKind::Real, ParamEncoding::F32, 13.62f, -1, "Delay Time 1", "Delay Lengths", number(1, 35)},
    {"DelayTime2", ParamKind::Real, ParamEncoding::F32, 15.66f, -1, "Delay Time 2", "Delay Lengths", number(1, 35)},
    {"DelayTime3", ParamKind::Real, ParamEncoding::F32, 17.52f, -1, "Delay Time 3", "Delay Lengths", number(1, 35)},
    {"DelayTime4", ParamKind::Real, ParamEncoding::F32, 19.02f, -1, "Delay Time 4", "Delay Lengths", number(1, 35)},
    {"DelayTime5", ParamKind::Real, ParamEncoding::F32, 20.83f, -1, "Delay Time 5", "Delay Lengths", number(1, 35)},
    {"DelayTime6", ParamKind::Real, ParamEncoding::F32, 22.60f, -1, "Delay Time 6", "Delay Lengths", number(1, 35)},
    {"DelayTime7", ParamKind::Real, ParamEncoding::F32, 24.05f, -1, "Delay Time 7", "Delay Lengths", number(1, 35)},
    {"DelayTime8", ParamKind::Real, ParamEncoding::F32, 24.78f, -1, "Delay Time 8", "Delay Lengths", number(1, 35)},
    {"DelayTime9", ParamKind::Real, ParamEncoding::F32, 25.60f, -1, "Delay Time 9", "Delay Lengths", number(1, 35)},
    {"DelayTime10", ParamKind::Real, ParamEncoding::F32, 26.09f, -1, "Delay Time 10", "Delay Lengths", number(1, 35)},
    {"DelayTime11", ParamKind::Real, ParamEncoding::F32, 26.55f, -1, "Delay Time 11", "Delay Lengths", number(1, 35)},
    {"DelayTime12", ParamKind::Real, ParamEncoding::F32, 26.91f, -1, "Delay Time 12", "Delay Lengths", number(1, 35)},
    {"DelayTime13", ParamKind::Real, ParamEncoding::F32, 28.04f, -1, "Delay Time 13", "Delay Lengths", number(1, 35)},
    {"DelayTime14", ParamKind::Real, ParamEncoding::F32, 29.09f, -1, "Delay Time 14", "Delay Lengths", number(1, 35)},
    {"DelayTime15", ParamKind::Real, ParamEncoding::F32, 29.90f, -1, "Delay Time 15", "Delay Lengths", number(1, 35)},
    {"DelayTime16", ParamKind::Real, ParamEncoding::F32, 30.86f, -1, "Delay Time 16", "Delay Lengths", number(1, 35)},
};

consteval std::size_t param_offset(std::span<const PluginParam> params, std::string_view name) {
    std::size_t offset = 0;
    for (const PluginParam& param : params) {
        if (param.name == name) {
            return offset;
        }
        offset += (param.encoding == ParamEncoding::U8 || param.encoding == ParamEncoding::Flag) ? 1 : 4;
    }
    throw "parameter not found";
}

constexpr std::size_t kMatrixDelayCountOffset = param_offset(kMatrixReverb, "NumberOfDelays");
constexpr std::size_t kMatrixDelayModeOffset = param_offset(kMatrixReverb, "DelayLengthsMode");
static_assert(kMatrixDelayCountOffset == 8);
static_assert(kMatrixDelayModeOffset == 25);

// Guitar Distortion: 126 bytes; a pre and a post EQ of three bands.
constexpr PluginParam kGuitarDistortion[] = {
    {"PreEQBand1FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 0, "Pre-Distortion EQ Band 1 Filter Type",
     "Pre-Distortion EQ/Band 1", choice(kPreEQBandFilterTypeChoices)},
    {"PreEQBand1Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 1, "Pre-Distortion EQ Band 1 Gain",
     "Pre-Distortion EQ/Band 1", number(-48, 48)},
    {"PreEQBand1Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 2, "Pre-Distortion EQ Band 1 Frequency",
     "Pre-Distortion EQ/Band 1", number(20, 20000)},
    {"PreEQBand1QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 3, "Pre-Distortion EQ Band 1 Quality Factor",
     "Pre-Distortion EQ/Band 1", number(0.1, 20)},
    {"PreEQBand1Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 4, "Pre-Distortion EQ Band 1 Enable",
     "Pre-Distortion EQ/Band 1", flag()},
    {"PreEQBand2FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 10, "Pre-Distortion EQ Band 2 Filter Type",
     "Pre-Distortion EQ/Band 2", choice(kPreEQBandFilterTypeChoices)},
    {"PreEQBand2Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 11, "Pre-Distortion EQ Band 2 Gain",
     "Pre-Distortion EQ/Band 2", number(-48, 48)},
    {"PreEQBand2Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 12, "Pre-Distortion EQ Band 2 Frequency",
     "Pre-Distortion EQ/Band 2", number(20, 20000)},
    {"PreEQBand2QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 13, "Pre-Distortion EQ Band 2 Quality Factor",
     "Pre-Distortion EQ/Band 2", number(0.1, 20)},
    {"PreEQBand2Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 14, "Pre-Distortion EQ Band 2 Enable",
     "Pre-Distortion EQ/Band 2", flag()},
    {"PreEQBand3FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 20, "Pre-Distortion EQ Band 3 Filter Type",
     "Pre-Distortion EQ/Band 3", choice(kPreEQBandFilterTypeChoices)},
    {"PreEQBand3Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 21, "Pre-Distortion EQ Band 3 Gain",
     "Pre-Distortion EQ/Band 3", number(-48, 48)},
    {"PreEQBand3Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 22, "Pre-Distortion EQ Band 3 Frequency",
     "Pre-Distortion EQ/Band 3", number(20, 20000)},
    {"PreEQBand3QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 23, "Pre-Distortion EQ Band 3 Quality Factor",
     "Pre-Distortion EQ/Band 3", number(0.1, 20)},
    {"PreEQBand3Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 24, "Pre-Distortion EQ Band 3 Enable",
     "Pre-Distortion EQ/Band 3", flag()},
    {"PostEQBand1FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 30, "Post-Distortion EQ Band 1 Filter Type",
     "Post-Distortion EQ/Band 1", choice(kPreEQBandFilterTypeChoices)},
    {"PostEQBand1Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 31, "Post-Distortion EQ Band 1 Gain",
     "Post-Distortion EQ/Band 1", number(-48, 48)},
    {"PostEQBand1Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 32, "Post-Distortion EQ Band 1 Frequency",
     "Post-Distortion EQ/Band 1", number(20, 20000)},
    {"PostEQBand1QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 33, "Post-Distortion EQ Band 1 Quality Factor",
     "Post-Distortion EQ/Band 1", number(0.1, 20)},
    {"PostEQBand1Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 34, "Post-Distortion EQ Band 1 Enable",
     "Post-Distortion EQ/Band 1", flag()},
    {"PostEQBand2FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 40, "Post-Distortion EQ Band 2 Filter Type",
     "Post-Distortion EQ/Band 2", choice(kPreEQBandFilterTypeChoices)},
    {"PostEQBand2Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 41, "Post-Distortion EQ Band 2 Gain",
     "Post-Distortion EQ/Band 2", number(-48, 48)},
    {"PostEQBand2Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 42, "Post-Distortion EQ Band 2 Frequency",
     "Post-Distortion EQ/Band 2", number(20, 20000)},
    {"PostEQBand2QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 43, "Post-Distortion EQ Band 2 Quality Factor",
     "Post-Distortion EQ/Band 2", number(0.1, 20)},
    {"PostEQBand2Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 44, "Post-Distortion EQ Band 2 Enable",
     "Post-Distortion EQ/Band 2", flag()},
    {"PostEQBand3FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 50, "Post-Distortion EQ Band 3 Filter Type",
     "Post-Distortion EQ/Band 3", choice(kPreEQBandFilterTypeChoices)},
    {"PostEQBand3Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 51, "Post-Distortion EQ Band 3 Gain",
     "Post-Distortion EQ/Band 3", number(-48, 48)},
    {"PostEQBand3Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 52, "Post-Distortion EQ Band 3 Frequency",
     "Post-Distortion EQ/Band 3", number(20, 20000)},
    {"PostEQBand3QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 53, "Post-Distortion EQ Band 3 Quality Factor",
     "Post-Distortion EQ/Band 3", number(0.1, 20)},
    {"PostEQBand3Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 54, "Post-Distortion EQ Band 3 Enable",
     "Post-Distortion EQ/Band 3", flag()},
    {"DistortionType", ParamKind::Int, ParamEncoding::U32, 0.0f, 60, "Distortion Type", "Distortion",
     choice(kDistortionTypeChoices)},
    {"DistortionDrive", ParamKind::Real, ParamEncoding::F32, 50.0f, 61, "Distortion Drive", "Distortion",
     number(0, 100)},
    {"DistortionTone", ParamKind::Real, ParamEncoding::F32, 50.0f, 62, "Distortion Tone", "Distortion", number(0, 100)},
    {"Rectification", ParamKind::Real, ParamEncoding::F32, 0.0f, 63, "Distortion Rectification", "Distortion",
     number(0, 100)},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 64, "Output Gain", "Output", number(-24, 24)},
    {"WetDryMix", ParamKind::Real, ParamEncoding::F32, 100.0f, 65, "Wet/Dry Mix", "Output", number(0, 100)},
};

// Pitch Shifter: 38 bytes.
constexpr PluginParam kPitchShifter[] = {
    {"Input", ParamKind::Int, ParamEncoding::U32, 0.0f, 0, "Input", "", choice(kInputChoices)},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, -96.0f, 3, "Dry Level", "Output Levels", number(-96, 24)},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Wet Level", "Output Levels", number(-96, 24)},
    {"DelayTime", ParamKind::Real, ParamEncoding::F32, 50.0f, 5, "Delay Time", "", number(10, 400)},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 0.0f, 1, "Process LFE", "", flag()},
    {"SyncDry", ParamKind::Bool, ParamEncoding::U8, 0.0f, 2, "Delay Dry", "", flag()},
    {"Pitch", ParamKind::Real, ParamEncoding::F32, 0.0f, 6, "Pitch Shift", "", number(-2400, 2400)},
    {"FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 7, "Filter Type", "Filter", choice(kFilterTypeChoices)},
    {"FilterGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 8, "Filter Gain", "Filter", number(-24, 24)},
    {"FilterFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 9, "Filter Frequency", "Filter",
     number(20, 20000)},
    {"FilterQFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 10, "Filter Q Factor", "Filter", number(0.1, 20)},
};

// Harmonizer: 68 bytes; two voices, then the common properties.
constexpr PluginParam kHarmonizer[] = {
    {"Voice1Enable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6, "Voice 1 Enable", "Voice 1", flag()},
    {"Voice1Pitch", ParamKind::Real, ParamEncoding::F32, 0.0f, 7, "Voice 1 Pitch", "Voice 1", number(-2400, 2400)},
    {"Voice1Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 8, "Voice 1 Gain", "Voice 1", number(-96, 24)},
    {"Voice1FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 9, "Voice 1 Filter Type", "Voice 1/Filter",
     choice(kFilterTypeChoices)},
    {"Voice1FilterGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 10, "Voice 1 Filter Gain", "Voice 1/Filter",
     number(-24, 24)},
    {"Voice1FilterFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 11, "Voice 1 Filter Frequency",
     "Voice 1/Filter", number(20, 20000)},
    {"Voice1FilterQFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 12, "Voice 1 Filter Q Factor", "Voice 1/Filter",
     number(0.1, 20)},
    {"Voice2Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 13, "Voice 2 Enable", "Voice 2", flag()},
    {"Voice2Pitch", ParamKind::Real, ParamEncoding::F32, 0.0f, 14, "Voice 2 Pitch", "Voice 2", number(-2400, 2400)},
    {"Voice2Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 15, "Voice 2 Gain", "Voice 2", number(-96, 24)},
    {"Voice2FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 16, "Voice 2 Filter Type", "Voice 2/Filter",
     choice(kFilterTypeChoices)},
    {"Voice2FilterGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 17, "Voice 2 Filter Gain", "Voice 2/Filter",
     number(-24, 24)},
    {"Voice2FilterFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 18, "Voice 2 Filter Frequency",
     "Voice 2/Filter", number(20, 20000)},
    {"Voice2FilterQFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 19, "Voice 2 Filter Q Factor", "Voice 2/Filter",
     number(0.1, 20)},
    {"Input", ParamKind::Int, ParamEncoding::U32, 0.0f, 0, "Input", "", choice(kInputChoices2)},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 3, "Dry Level", "Output Levels", number(-96, 24)},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Wet Level", "Output Levels", number(-96, 24)},
    {"WindowSize", ParamKind::Int, ParamEncoding::U32, 1024.0f, 5, "Window Size", "", number(256, 4096)},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 0.0f, 1, "Process LFE", "", flag()},
    {"SyncDry", ParamKind::Bool, ParamEncoding::U8, 1.0f, 2, "Delay Dry", "", flag()},
};

// McDSP FutzBox: 139 bytes, the 40 properties in the order of the plugin's
// description (not of their ids).
constexpr PluginParam kMcDspFutzBox[] = {
    {"FiltersEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 50, "", "", flag()},
    {"FiltersLPFSlope", ParamKind::Int, ParamEncoding::U32, 0.0f, 51, "", "", choice(kFiltersLPFSlopeChoices)},
    {"FiltersLPFFreq", ParamKind::Real, ParamEncoding::F32, 18000.0f, 52, "", "", number(20.0, 20000.0)},
    {"FiltersLPFQ", ParamKind::Real, ParamEncoding::F32, 0.0f, 53, "", "", number(0.0, 100.0)},
    {"FiltersHPFSlope", ParamKind::Int, ParamEncoding::U32, 0.0f, 54, "", "", choice(kFiltersLPFSlopeChoices)},
    {"FiltersHPFFreq", ParamKind::Real, ParamEncoding::F32, 40.0f, 55, "", "", number(20.0, 20000.0)},
    {"FiltersHPFQ", ParamKind::Real, ParamEncoding::F32, 0.0f, 56, "", "", number(0.0, 100.0)},
    {"DistortionEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 0, "", "", flag()},
    {"DistortionMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 1, "", "", choice(kDistortionModeChoices)},
    {"DistortionAmount", ParamKind::Real, ParamEncoding::F32, 0.0f, 2, "", "", number(0.0, 100.0)},
    {"DistortionIntensity", ParamKind::Real, ParamEncoding::F32, 0.0f, 3, "", "", number(0.0, 100.0)},
    {"DistortionRectify", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "", "", number(0.0, 100.0)},
    {"EQEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 60, "", "", flag()},
    {"EQFilterType", ParamKind::Int, ParamEncoding::U32, 1.0f, 61, "", "", choice(kEQFilterTypeChoices)},
    {"EQFreq", ParamKind::Real, ParamEncoding::F32, 1000.0f, 62, "", "", number(20.0, 20000.0)},
    {"EQQ", ParamKind::Real, ParamEncoding::F32, 0.0f, 63, "", "", number(0.0, 100.0)},
    {"EQGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 64, "", "", number(-12.0, 12.0)},
    {"NoiseEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 70, "", "", flag()},
    {"NoiseLevel", ParamKind::Real, ParamEncoding::F32, -96.0f, 71, "", "", number(-96.0, 0.0)},
    {"NoiseLPFFreq", ParamKind::Real, ParamEncoding::F32, 18000.0f, 72, "", "", number(20.0, 20000.0)},
    {"NoiseHPFFreq", ParamKind::Real, ParamEncoding::F32, 40.0f, 73, "", "", number(20.0, 20000.0)},
    {"NoiseThresh", ParamKind::Real, ParamEncoding::F32, 0.0f, 74, "", "", number(-40.0, 0.0)},
    {"NoiseRange", ParamKind::Real, ParamEncoding::F32, -20.0f, 75, "", "", number(-40.0, 0.0)},
    {"NoiseRecovery", ParamKind::Real, ParamEncoding::F32, 20.0f, 76, "", "", number(2.0, 200.0)},
    {"SIMEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 20, "", "", flag()},
    {"SIMType", ParamKind::Int, ParamEncoding::U32, 0.0f, 21, "", "", number(0, 163)},
    {"SIMTuning", ParamKind::Real, ParamEncoding::F32, 100.0f, 22, "", "", number(50.0, 200.0)},
    {"GateEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 10, "", "", flag()},
    {"GateThreshold", ParamKind::Real, ParamEncoding::F32, -40.0f, 11, "", "", number(-80.0, 0.0)},
    {"GateRange", ParamKind::Real, ParamEncoding::F32, 0.0f, 12, "", "", number(-80.0, 0.0)},
    {"GateAttackTime", ParamKind::Real, ParamEncoding::F32, 1.0f, 13, "", "", number(0.1, 100.0)},
    {"GateHoldTime", ParamKind::Real, ParamEncoding::F32, 10.0f, 14, "", "", number(0.1, 100.0)},
    {"GateReleaseTime", ParamKind::Real, ParamEncoding::F32, 100.0f, 15, "", "", number(10.0, 1000.0)},
    {"LoFiEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 30, "", "", flag()},
    {"LoFiBitDepthType", ParamKind::Int, ParamEncoding::U32, 0.0f, 31, "", "", choice(kLoFiBitDepthTypeChoices)},
    {"LoFiDownSampleIndex", ParamKind::Int, ParamEncoding::U32, 0.0f, 32, "", "", choice(kLoFiDownSampleIndexChoices)},
    {"LoFiFilter", ParamKind::Real, ParamEncoding::F32, 0.0f, 33, "", "", number(0.0, 100.0)},
    {"InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 40, "", "", number(-24.0, 24.0)},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 41, "", "", number(-24.0, 24.0)},
    {"Balance", ParamKind::Real, ParamEncoding::F32, 100.0f, 42, "", "", number(0.0, 100.0)},
};

// Convolution Reverb: 56 bytes. The impulse response is a media of the effect,
// already processed by the authoring tool.
constexpr PluginParam kConvolutionReverb[] = {
    {"PreDelay", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "Pre Delay", "Reverb", number(0, 1000)},
    {"FrontRearDelay", ParamKind::Real, ParamEncoding::F32, 0.0f, 1, "Rear Delay", "Reverb", number(0, 200)},
    {"StereoWidth", ParamKind::Real, ParamEncoding::F32, 180.0f, 2, "Output Spread", "Output Levels", number(0, 180)},
    {"InputCenterLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 10, "Center Input Level", "Input Levels",
     number(-96.3, 0)},
    {"InputLFELevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 11, "LFE Input Level", "Input Levels",
     number(-96.3, 0)},
    {"InputStereoWidth", ParamKind::Real, ParamEncoding::F32, 0.0f, 33, "Input Spread", "Input Levels", number(0, 180)},
    {"FrontLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 20, "Reverb Front Level", "Reverb Levels",
     number(-96.3, 0)},
    {"RearLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 21, "Reverb Rear Level", "Reverb Levels",
     number(-96.3, 0)},
    {"CenterLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 22, "Reverb Center Level", "Reverb Levels",
     number(-96.3, 0)},
    {"LFELevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 23, "Reverb LFE Level", "Reverb Levels",
     number(-96.3, 0)},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 30, "Dry Level", "Output Levels", number(-96.3, 24)},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 31, "Wet Level", "Output Levels", number(-96.3, 24)},
    {"AlgoTypeSelect", ParamKind::Int, ParamEncoding::U32, 0.0f, 32, "Reverb Type", "Reverb",
     choice(kAlgoTypeSelectChoices)},
    {"InputThreshold", ParamKind::Real, ParamEncoding::F32, -60.0f, 34, "Input Threshold",
     "Impulse Response/Optimization", number(-96.3, 30.0)},
};

template <std::size_t Index, std::size_t Count, std::size_t Extra>
constexpr auto insert_params(const PluginParam (&base)[Count], const PluginParam (&extra)[Extra]) {
    std::array<PluginParam, Count + Extra> result{};
    const auto at = std::copy_n(base, Index, result.begin());
    std::copy(base + Index, base + Count, std::copy_n(extra, Extra, at));
    return result;
}

constexpr PluginParam kMeterInfiniteHold[] = {
    {"InfiniteHold", ParamKind::Bool, ParamEncoding::U8, 0.0f, 9, "", "Dynamics", flag(), true},
};
// The v144+ Meter inserts InfiniteHold before the mode, scope and output ID.
constexpr auto kMeter2023 = insert_params<5>(kMeter, kMeterInfiniteHold);

constexpr Choice kDistortionIntensityModeChoices[] = {{0, "Orig"}, {1, "Tuned"}};
constexpr Choice kDistortionChopModeChoices[] = {{0, "Single"}, {1, "Multi"}};
constexpr PluginParam kFutzBoxDistortion2023[] = {
    {"DistortionIntensityMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 5, "", "",
     choice(kDistortionIntensityModeChoices), true},
    {"DistortionWobble", ParamKind::Real, ParamEncoding::F32, 0.0f, 6, "", "", number(0, 100), true},
    {"DistortionChopAmount", ParamKind::Real, ParamEncoding::F32, 0.0f, 7, "", "", number(0, 100), true},
    {"DistortionChopMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 8, "", "", choice(kDistortionChopModeChoices),
     true},
};
constexpr auto kMcDspFutzBox2023 = [] {
    constexpr auto expanded = insert_params<12>(kMcDspFutzBox, kFutzBoxDistortion2023);
    std::array<PluginParam, expanded.size() + 1> result{};
    *std::copy(expanded.begin(), expanded.end(), result.begin()) = {
        "Version", ParamKind::Int, ParamEncoding::U32, 0.0f, -1, "", "", number(), true};
    return result;
}();

// All examined v145+ Convolution blocks end in 2. Transfer the known properties
// and recover the IR format from its media header.
constexpr std::uint8_t kConvolution2023Trailer[] = {2};

// McDSP ML1: 20 bytes, the properties in the order of their ids.
constexpr PluginParam kMcDspMl1[] = {
    {"Ceiling", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "", "", number(-36.0, 0.0)},
    {"Threshold", ParamKind::Real, ParamEncoding::F32, 0.0f, 1, "", "", number(-36.0, 0.0)},
    {"Knee", ParamKind::Real, ParamEncoding::F32, 0.0f, 2, "", "", number(0.0, 100.0)},
    {"Release", ParamKind::Real, ParamEncoding::F32, 10.0f, 3, "", "", number(1.0, 5000.0)},
    {"Mode", ParamKind::Int, ParamEncoding::U32, 0.0f, 4, "", "", choice(kModeChoices)},
};

// iZotope Trash Multiband Distortion: 152 bytes, the 38 properties in the
// order of their ids (two distortions per band, then the crossovers).
constexpr PluginParam kTrashMultibandDistortion[] = {
    {"Distortion1Band1InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "Distortion 1 Band 1 Input Gain", "",
     number(-30, 20)},
    {"Distortion1Band1Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 1, "Distortion 1 Band 1 Overdrive", "",
     number(0, 10)},
    {"Distortion1Band1Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 2, "Distortion 1 Band 1 Trash", "",
     number(0, 1)},
    {"Distortion1Band1Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 3, "Distortion 1 Band 1 Mix", "",
     number(0, 100)},
    {"Distortion1Band1OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Distortion 1 Band 1 Output Gain", "",
     number(-30, 20)},
    {"Distortion1Band1Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 5, "Distortion 1 Band 1 Type", "",
     choice(kDistortionBandTypeChoices)},
    {"Distortion2Band1InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 6, "Distortion 2 Band 1 Input Gain", "",
     number(-30, 20)},
    {"Distortion2Band1Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 7, "Distortion 2 Band 1 Overdrive", "",
     number(0, 10)},
    {"Distortion2Band1Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 8, "Distortion 2 Band 1 Trash", "",
     number(0, 1)},
    {"Distortion2Band1Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 9, "Distortion 2 Band 1 Mix", "",
     number(0, 100)},
    {"Distortion2Band1OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 10, "Distortion 2 Band 1 Output Gain", "",
     number(-30, 20)},
    {"Distortion2Band1Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 11, "Distortion 2 Band 1 Type", "",
     choice(kDistortionBandTypeChoices)},
    {"Distortion1Band2InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 12, "Distortion 1 Band 2 Input Gain", "",
     number(-30, 20)},
    {"Distortion1Band2Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 13, "Distortion 1 Band 2 Overdrive", "",
     number(0, 10)},
    {"Distortion1Band2Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 14, "Distortion 1 Band 2 Trash", "",
     number(0, 1)},
    {"Distortion1Band2Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 15, "Distortion 1 Band 2 Mix", "",
     number(0, 100)},
    {"Distortion1Band2OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 16, "Distortion 1 Band 2 Output Gain", "",
     number(-30, 20)},
    {"Distortion1Band2Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 17, "Distortion 1 Band 2 Type", "",
     choice(kDistortionBandTypeChoices)},
    {"Distortion2Band2InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 18, "Distortion 2 Band 2 Input Gain", "",
     number(-30, 20)},
    {"Distortion2Band2Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 19, "Distortion 2 Band 2 Overdrive", "",
     number(0, 10)},
    {"Distortion2Band2Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 20, "Distortion 2 Band 2 Trash", "",
     number(0, 1)},
    {"Distortion2Band2Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 21, "Distortion 2 Band 2 Mix", "",
     number(0, 100)},
    {"Distortion2Band2OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 22, "Distortion 2 Band 2 Output Gain", "",
     number(-30, 20)},
    {"Distortion2Band2Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 23, "Distortion 2 Band 2 Type", "",
     choice(kDistortionBandTypeChoices)},
    {"Distortion1Band3InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 24, "Distortion 1 Band 3 Input Gain", "",
     number(-30, 20)},
    {"Distortion1Band3Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 25, "Distortion 1 Band 3 Overdrive", "",
     number(0, 10)},
    {"Distortion1Band3Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 26, "Distortion 1 Band 3 Trash", "",
     number(0, 1)},
    {"Distortion1Band3Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 27, "Distortion 1 Band 3 Mix", "",
     number(0, 100)},
    {"Distortion1Band3OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 28, "Distortion 1 Band 3 Output Gain", "",
     number(-30, 20)},
    {"Distortion1Band3Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 29, "Distortion 1 Band 3 Type", "",
     choice(kDistortionBandTypeChoices)},
    {"Distortion2Band3InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 30, "Distortion 2 Band 3 Input Gain", "",
     number(-30, 20)},
    {"Distortion2Band3Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 31, "Distortion 2 Band 3 Overdrive", "",
     number(0, 10)},
    {"Distortion2Band3Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 32, "Distortion 2 Band 3 Trash", "",
     number(0, 1)},
    {"Distortion2Band3Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 33, "Distortion 2 Band 3 Mix", "",
     number(0, 100)},
    {"Distortion2Band3OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 34, "Distortion 2 Band 3 Output Gain", "",
     number(-30, 20)},
    {"Distortion2Band3Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 35, "Distortion 2 Band 3 Type", "",
     choice(kDistortionBandTypeChoices)},
    {"MultibandCrossover1", ParamKind::Real, ParamEncoding::F32, 5000.0f, 36, "Multiband Crossover 1", "",
     number(20, 20000)},
    {"MultibandCrossover2", ParamKind::Real, ParamEncoding::F32, 10000.0f, 37, "Multiband Crossover 2", "",
     number(20, 20000)},
};

// ---- Source plugins (built with the authoring tool 2019.2.9)

// Sine: 16 bytes.
constexpr PluginParam kSine[] = {
    {"SineFrequency", ParamKind::Real, ParamEncoding::F32, 440.0f, 0, "Frequency", "Sine Parameters",
     number(20, 20000)},
    {"SineGain", ParamKind::Real, ParamEncoding::F32, -12.0f, 1, "Gain", "Sine Parameters", number(-96.3, 0)},
    {"SineDuration", ParamKind::Real, ParamEncoding::F32, 1.0f, 2, "Duration", "Sine Parameters", number(0.001, 3600)},
    {"ChannelMask", ParamKind::Int, ParamEncoding::U32, 4.0f, 3, "Channel", "Sine Parameters",
     choice(kChannelMaskChoices)},
};

// Silence: 12 bytes.
constexpr PluginParam kSilence[] = {
    {"Length", ParamKind::Real, ParamEncoding::F32, 1.0f, 0, "Duration", "Length", number(0.001, 3600)},
    {"LengthMin", ParamKind::Real, ParamEncoding::F32, 0.0f, 1, "Random Min", "Length", number(-3600, 0)},
    {"LengthMax", ParamKind::Real, ParamEncoding::F32, 0.0f, 2, "Random Max", "Length", number(0, 3600)},
};

// Tone Generator: 69 bytes.
constexpr PluginParam kToneGenerator[] = {
    {"WaveGain", ParamKind::Real, ParamEncoding::F32, -12.0f, 0, "Gain", "Waveform", number(-96.3, 0)},
    {"StartFreq", ParamKind::Real, ParamEncoding::F32, 1000.0f, 1, "Start Frequency", "Frequency", number(20, 20000)},
    {"StopFreq", ParamKind::Real, ParamEncoding::F32, 1000.0f, 6, "Stop Frequency", "Frequency/Sweep Frequency",
     number(20, 20000)},
    {"StartFreqRandMin", ParamKind::Real, ParamEncoding::F32, 0.0f, 2, "Start Frequency Random Min", "Frequency",
     number(-12000, 0)},
    {"StartFreqRandMax", ParamKind::Real, ParamEncoding::F32, 0.0f, 3, "Start Frequency Random Max", "Frequency",
     number(0, 12000)},
    {"SweepFreq", ParamKind::Bool, ParamEncoding::U8, 0.0f, 4, "Sweep Frequency", "Frequency/Sweep Frequency", flag()},
    {"SweepFreqType", ParamKind::Int, ParamEncoding::U32, 0.0f, 5, "Sweep Frequency Type", "Frequency/Sweep Frequency",
     choice(kSweepFreqTypeChoices)},
    {"StopFreqRandMin", ParamKind::Real, ParamEncoding::F32, 0.0f, 7, "Stop Frequency Random Min",
     "Frequency/Sweep Frequency", number(-12000, 0)},
    {"StopFreqRandMax", ParamKind::Real, ParamEncoding::F32, 0.0f, 8, "Start Frequency Random Max",
     "Frequency/Sweep Frequency", number(0, 12000)},
    {"WaveType", ParamKind::Int, ParamEncoding::U32, 0.0f, 9, "Waveform", "Waveform", choice(kWaveTypeChoices)},
    {"DurMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 10, "Duration Mode", "Duration", choice(kDurModeChoices)},
    {"FixDur", ParamKind::Real, ParamEncoding::F32, 1.0f, 11, "Fixed Duration", "Duration", number(0.001, 3600)},
    {"AttackTime", ParamKind::Real, ParamEncoding::F32, 0.0f, 12, "Attack Time", "Duration", number(0, 3600)},
    {"DecayTime", ParamKind::Real, ParamEncoding::F32, 0.0f, 13, "Decay Time", "Duration", number(0, 3600)},
    {"SustainTime", ParamKind::Real, ParamEncoding::F32, 1.0f, 14, "Sustain Time", "Duration", number(0, 3600)},
    {"SustainLevel", ParamKind::Real, ParamEncoding::F32, -12.0f, 15, "Sustain Level", "Duration", number(-96.3, 0)},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.0f, 16, "Release Time", "Duration", number(0, 3600)},
    {"ChannelMask", ParamKind::Int, ParamEncoding::U32, 4.0f, 17, "Channel", "Waveform", choice(kChannelMaskChoices)},
};

// Synth One: 48 bytes; its bools are 0x00 / 0xFF.
constexpr PluginParam kSynthOne[] = {
    {"FrequencyMode", ParamKind::Int, ParamEncoding::U8, 0.0f, 1, "Frequency Mode", "Input",
     choice(kFrequencyModeChoices)},
    {"BaseFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 2, "Base Frequency", "Input", number(20, 20000)},
    {"OperationMode", ParamKind::Int, ParamEncoding::U8, 0.0f, 3, "Operation Mode", "Output",
     choice(kOperationModeChoices)},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Output Level", "Output", number(-96.0, 24.0)},
    {"NoiseShape", ParamKind::Int, ParamEncoding::U8, 0.0f, 5, "Noise Shape", "Noise", choice(kNoiseShapeChoices)},
    {"NoiseLevel", ParamKind::Real, ParamEncoding::F32, -96.0f, 6, "Noise Level", "Noise", number(-96.0, 24.0)},
    {"FmAmount", ParamKind::Real, ParamEncoding::F32, 0.0f, 17, "FM Amount", "Output", number(0, 100)},
    {"OverSampling", ParamKind::Bool, ParamEncoding::Flag, 1.0f, 18, "Over-sampling", "Quality", flag(0xFF)},
    {"Osc1Waveform", ParamKind::Int, ParamEncoding::U8, 0.0f, 7, "Osc1 Waveform", "Oscillator 1",
     choice(kOscWaveformChoices)},
    {"Osc1Invert", ParamKind::Bool, ParamEncoding::Flag, 0.0f, 11, "Osc1 Invert", "Oscillator 1", flag(0xFF)},
    {"Osc1Transpose", ParamKind::Int, ParamEncoding::I32, 0.0f, 8, "Osc1 Transpose", "Oscillator 1",
     number(-3600, 3600)},
    {"Osc1Level", ParamKind::Real, ParamEncoding::F32, -6.0f, 9, "Osc1 Level", "Oscillator 1", number(-96.0, 24.0)},
    {"Osc1Pwm", ParamKind::Real, ParamEncoding::F32, 50.0f, 10, "Osc1 PWM", "Oscillator 1", number(0.0, 100.0)},
    {"Osc2Waveform", ParamKind::Int, ParamEncoding::U8, 0.0f, 12, "Osc2 Waveform", "Oscillator 2",
     choice(kOscWaveformChoices)},
    {"Osc2Invert", ParamKind::Bool, ParamEncoding::Flag, 0.0f, 16, "Osc2 Invert", "Oscillator 2", flag(0xFF)},
    {"Osc2Transpose", ParamKind::Int, ParamEncoding::I32, 0.0f, 13, "Osc2 Transpose", "Oscillator 2",
     number(-3600, 3600)},
    {"Osc2Level", ParamKind::Real, ParamEncoding::F32, -6.0f, 14, "Osc2 Level", "Oscillator 2", number(-96.0, 24.0)},
    {"Osc2Pwm", ParamKind::Real, ParamEncoding::F32, 50.0f, 15, "Osc2 PWM", "Oscillator 2", number(0.0, 100.0)},
};

// Audio Input: 4 bytes.
constexpr PluginParam kAudioInput[] = {
    {"AudioInputGain", ParamKind::Real, ParamEncoding::F32, -12.0f, 1, "Gain", "Audio Input", number(-96.3, 0)},
};

constexpr Choice kSoundSeedAirChannelChoices[] = {
    {0, "1.0"},
    {1, "2.0"},
    {2, "4.0"},
};

constexpr Choice kSoundSeedNoiseColorChoices[] = {
    {0, "White"},
    {1, "Pink"},
    {2, "Red"},
    {3, "Purple"},
};

// SoundSeed Air Wind: 89-byte fixed prefix, followed by deflectors and automation curves.
constexpr PluginParam kSoundSeedWind[] = {
    {"Duration", ParamKind::Real64, ParamEncoding::F32, 10.0f, 42, "Duration", "Duration", number(0.1, 3600.0)},
    {"DurationRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 43, "Duration Random", "Duration",
     number(0.0, 3600.0)},
    {"ChannelMask", ParamKind::Int16, ParamEncoding::U16, 1.0f, 40, "Channels", "Output",
     choice(kSoundSeedAirChannelChoices)},
    {"MinDistance", ParamKind::Real, ParamEncoding::F32, 5.0f, 44, "Minimum Distance", "Attenuation",
     number(0.1, 50.0)},
    {"AttenuationRollOff", ParamKind::Real, ParamEncoding::F32, 1.0f, 45, "Roll-off Factor", "Attenuation",
     number(0.0, 4.0)},
    {"VelocityDynamicRange", ParamKind::Real, ParamEncoding::F32, 0.5f, 46, "Dynamic Range", "Output",
     number(0.0, 1.0)},
    {"PlaybackRate", ParamKind::Real, ParamEncoding::F32, 1.0f, 48, "Playback Rate", "Duration", number(0.1, 10.0)},
    {"AverageVelocity", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "Wind Speed", "Wind Speed",
     number(-2400.0, 2400.0)},
    {"AverageVelocityRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 1, "Wind Speed Random", "Wind Speed",
     number(0.0, 2400.0)},
    {"AverageVelocityAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 2, "Wind Speed Automate", "Wind Speed",
     flag()},
    {"Direction", ParamKind::Real, ParamEncoding::F32, 0.0f, 3, "Direction", "Direction", number(-180.0, 180.0)},
    {"DirectionRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Direction Random", "Direction",
     number(0.0, 180.0)},
    {"DirectionAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 5, "Direction Automate", "Direction", flag()},
    {"Variability", ParamKind::Real, ParamEncoding::F32, 0.25f, 6, "Variability", "Variability", number(0.0, 1.0)},
    {"VariabilityRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 7, "Variability Random", "Variability",
     number(0.0, 0.5)},
    {"VariabilityAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 8, "Variability Automate", "Variability", flag()},
    {"Gustiness", ParamKind::Real, ParamEncoding::F32, 0.5f, 9, "Gustiness", "Gustiness", number(0.0, 1.0)},
    {"GustinessRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 10, "Gustiness Random", "Gustiness",
     number(0.0, 0.5)},
    {"GustinessAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 11, "Gustiness Automate", "Gustiness", flag()},
    {"FrequencyScale", ParamKind::Real, ParamEncoding::F32, 0.0f, 20, "Frequency Shift", "Frequency Shift",
     number(-4.0, 4.0)},
    {"FrequencyScaleRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 21, "Frequency Shift Random", "Frequency Shift",
     number(0.0, 4.0)},
    {"FrequencyScaleAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 22, "Frequency Shift Automate",
     "Frequency Shift", flag()},
    {"QFactorScale", ParamKind::Real, ParamEncoding::F32, 0.0f, 23, "Q Factor Shift", "Q Factor Shift",
     number(-4.0, 4.0)},
    {"QFactorScaleRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 24, "Q Factor Shift Random", "Q Factor Shift",
     number(0.0, 4.0)},
    {"QFactorScaleAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 25, "Q Factor Shift Automate", "Q Factor Shift",
     flag()},
    {"GainOffset", ParamKind::Real, ParamEncoding::F32, 0.0f, 26, "Gain Offset", "Gain Offset", number(-96.3, 24.0)},
    {"GainOffsetRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 27, "Gain Offset Random", "Gain Offset",
     number(0.0, 48.0)},
    {"GainOffsetAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 28, "Gain Offset Automate", "Gain Offset", flag()},
};

// SoundSeed Air Woosh: 75-byte fixed prefix, followed by deflectors, automation curves and path.
constexpr PluginParam kSoundSeedWoosh[] = {
    {"Duration", ParamKind::Real64, ParamEncoding::F32, 0.5f, 42, "Duration", "Duration", number(0.1, 3600.0)},
    {"DurationRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 43, "Duration Random", "Duration",
     number(0.0, 3600.0)},
    {"ChannelMask", ParamKind::Int, ParamEncoding::U16, 1.0f, 40, "Channels", "Output",
     choice(kSoundSeedAirChannelChoices)},
    {"MinDistance", ParamKind::Real, ParamEncoding::F32, 10.0f, 44, "Minimum Distance", "Attenuation",
     number(1.0, 100.0)},
    {"AttenuationRollOff", ParamKind::Real, ParamEncoding::F32, 1.0f, 45, "Roll-off Factor", "Attenuation",
     number(0.1, 4.0)},
    {"VelocityDynamicRange", ParamKind::Real, ParamEncoding::F32, 1.0f, 52, "Dynamic Range", "Output",
     number(0.0, 1.0)},
    {"PlaybackRate", ParamKind::Real, ParamEncoding::F32, 1.0f, 50, "Playback Rate", "Duration", number(0.1, 10.0)},
    {"NoiseColor", ParamKind::Int16, ParamEncoding::U16, 0.0f, 46, "Noise Color", "Noise",
     choice(kSoundSeedNoiseColorChoices)},
    {"SpeedPointTimeRandom", ParamKind::Real, ParamEncoding::F32, 0.5f, 47, "Point Time Random", "Object Speed",
     number(0.0, 1.0)},
    {"SpeedPointSpeedRandom", ParamKind::Real, ParamEncoding::F32, 10.0f, 48, "Point Speed Random", "Object Speed",
     number(0.0, 50.0)},
    {"DistanceAttenuation", ParamKind::Bool, ParamEncoding::U8, 1.0f, 49, "Distance Attenuation Enable", "Attenuation",
     flag()},
    {"Oversampling", ParamKind::Int16, ParamEncoding::U16, 1.0f, 51, "Oversampling", "Quality", number(1, 8)},
    {"Speed", ParamKind::Real, ParamEncoding::F32, 0.0f, 0, "Object Speed", "Object Speed", number(-50.0, 50.0)},
    {"SpeedRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 1, "Object Speed Random", "Object Speed",
     number(0.0, 50.0)},
    {"SpeedAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 2, "Object Speed Automate", "Object Speed", flag()},
    {"FrequencyScale", ParamKind::Real, ParamEncoding::F32, 0.0f, 20, "Frequency Shift", "Frequency Shift",
     number(-4.0, 4.0)},
    {"FrequencyScaleRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 21, "Frequency Shift Random", "Frequency Shift",
     number(0.0, 4.0)},
    {"FrequencyScaleAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 22, "Frequency Shift Automate",
     "Frequency Shift", flag()},
    {"QFactorScale", ParamKind::Real, ParamEncoding::F32, 0.0f, 23, "Q Factor Shift", "Q Factor Shift",
     number(-4.0, 4.0)},
    {"QFactorScaleRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 24, "Q Factor Shift Random", "Q Factor Shift",
     number(0.0, 4.0)},
    {"QFactorScaleAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 25, "Q Factor Shift Automate", "Q Factor Shift",
     flag()},
    {"GainOffset", ParamKind::Real, ParamEncoding::F32, 0.0f, 26, "Gain Offset", "Gain Offset", number(-96.3, 24.0)},
    {"GainOffsetRandom", ParamKind::Real, ParamEncoding::F32, 0.0f, 27, "Gain Offset Random", "Gain Offset",
     number(0.0, 48.0)},
    {"GainOffsetAutomate", ParamKind::Bool, ParamEncoding::U8, 0.0f, 28, "Gain Offset Automate", "Gain Offset", flag()},
};

// Wwise Reflect v2019.2–2021.1 (<= v141): 56-byte fixed prefix, followed by variable-length
// attenuation/filter curves. v145+ uses a 64-byte prefix.
constexpr Choice kReflectSmoothingChoices[] = {{0, "IIR"}, {1, "FIR"}};
constexpr Choice kReflectThresholdChoices[] = {{0, "Continuous"}, {1, "Step"}};
constexpr Choice kReflectOutputChoices[] = {
    {0, "Parent Bus"},        {16641, "Mono"},         {12546, "Stereo"},        {28931, "3.0"},
    {6304004, "4.0"},         {6353158, "5.1"},        {6549768, "7.1"},         {90239240, "5.1.2"},
    {90435850, "7.1.2"},      {761524492, "7.1.4"},    {516, "Ambisonics 1st"},  {521, "Ambisonics 2nd"},
    {528, "Ambisonics 3rd"},  {761327882, "Auro 9.1"}, {769716491, "Auro 10.1"}, {803270924, "Auro 11.1"},
    {803467534, "Auro 13.1"}, {33025, "LFE"},
};
constexpr PluginParam kReflect2019[] = {
    {"SpeedOfSound", ParamKind::Real, ParamEncoding::F32, 345.0f, 0, "Speed of Sound", "Reflect",
     number(0.001, 2147483648.0)},
    {"CenterPerc", ParamKind::Real, ParamEncoding::F32, 100.0f, 1, "Center Ratio", "Reflect", number(0, 100)},
    {"MaxReflections", ParamKind::Real, ParamEncoding::F32, 0.0f, 2, "Max Reflections", "Reflect", number(0, 1024)},
    {"Dry", ParamKind::Real, ParamEncoding::F32, -96.0f, 3, "Dry", "Reflect", number(-96, 24)},
    {"Wet", ParamKind::Real, ParamEncoding::F32, 0.0f, 4, "Output Level", "Reflect", number(-96, 24)},
    {"MaxDistance", ParamKind::Real, ParamEncoding::F32, 1000.0f, 5, "Max Distance", "Reflect",
     number(1, 2147483648.0)},
    {"BaseTextureFrequency", ParamKind::Real, ParamEncoding::F32, 250.0f, 6, "Base Texture Frequency", "Reflect",
     number(20, 1000)},
    {"FadeOutNbFrames", ParamKind::Int, ParamEncoding::I32, 3.0f, 7, "Fade-out Frames", "Reflect", number(1, 100)},
    {"ParamFilterCutoff", ParamKind::Real, ParamEncoding::F32, 0.5f, 8, "Distance Smoothing", "Reflect", number(0, 1)},
    {"ParamFilterType", ParamKind::Int, ParamEncoding::I32, 0.0f, 9, "Smoothing Type", "Reflect",
     choice(kReflectSmoothingChoices)},
    {"PitchThreshold", ParamKind::Real, ParamEncoding::F32, 2400.0f, 10, "Pitch Threshold", "Reflect", number(0, 9600)},
    {"DistanceThreshold", ParamKind::Real, ParamEncoding::F32, 0.0f, 11, "Distance Threshold", "Reflect",
     number(0, 2147483648.0)},
    {"ThresholdMode", ParamKind::Int, ParamEncoding::I32, 0.0f, 12, "Threshold Mode", "Reflect",
     choice(kReflectThresholdChoices)},
    {"OutputChannelConfig", ParamKind::Int, ParamEncoding::I32, 0.0f, 13, "Output Config", "Reflect",
     choice(kReflectOutputChoices)},
};

// The 2025 bank stores EQ controls in a header followed by one to eight band records.
// Keep the logical order used by playback, independent of the order on disk.
constexpr std::size_t kEqHeader = 19;
constexpr std::size_t kEqBandBytes = 14;
constexpr std::size_t kEqControls = 5;
constexpr std::size_t kMaxBands = 8;

struct EqBand {
    std::string_view group;
    std::array<std::string_view, kEqControls> names;
    float frequency;
};

constexpr std::array<EqBand, kMaxBands> kBands{{
    {"Band 1", {"FilterTypeBand1", "GainBand1", "FrequencyBand1", "QFactorBand1", "OnOffBand1"}, 60},
    {"Band 2", {"FilterTypeBand2", "GainBand2", "FrequencyBand2", "QFactorBand2", "OnOffBand2"}, 90},
    {"Band 3", {"FilterTypeBand3", "GainBand3", "FrequencyBand3", "QFactorBand3", "OnOffBand3"}, 300},
    {"Band 4", {"FilterTypeBand4", "GainBand4", "FrequencyBand4", "QFactorBand4", "OnOffBand4"}, 600},
    {"Band 5", {"FilterTypeBand5", "GainBand5", "FrequencyBand5", "QFactorBand5", "OnOffBand5"}, 900},
    {"Band 6", {"FilterTypeBand6", "GainBand6", "FrequencyBand6", "QFactorBand6", "OnOffBand6"}, 3000},
    {"Band 7", {"FilterTypeBand7", "GainBand7", "FrequencyBand7", "QFactorBand7", "OnOffBand7"}, 6000},
    {"Band 8", {"FilterTypeBand8", "GainBand8", "FrequencyBand8", "QFactorBand8", "OnOffBand8"}, 9000},
}};

constexpr auto kEq2025 = [] {
    std::array<PluginParam, kMaxBands * kEqControls + 2> params{};
    // Filter type, gain, frequency, Q and enable. The last is one bit in the header.
    constexpr std::array ids{1, 3, 2, 4, 0};
    constexpr std::array offsets{0, 6, 2, 10};
    for (std::size_t i = 0; i < kBands.size(); ++i) {
        auto band = std::span(params).subspan(i * kEqControls, kEqControls);
        for (std::size_t j = 0; j < band.size(); ++j) {
            auto& param = band[j];
            param = kParametricEQ[j];
            param.name = kBands[i].names[j];
            param.group = kBands[i].group;
            param.label = {};
            param.rtpc_id = static_cast<std::int16_t>(100 * (i + 1) + ids[j]);
            if (j < offsets.size()) {
                param.byte_offset = static_cast<int>(kEqHeader + i * kEqBandBytes + offsets[j]);
            }
        }
        band[0].encoding = ParamEncoding::U8;
        band[0].default_value = i == 0 ? 4.0f : 6.0f;
        band[2].default_value = kBands[i].frequency;
        band[3].edit = number(0.025, 100);
        band[4].default_value = i < 2 ? 1.0f : 0.0f;
        band[4].encoding = ParamEncoding::U32;
        band[4].byte_offset = 11;
        band[4].bit = static_cast<int>(i);
    }
    auto& output = params[params.size() - 2];
    output = kParametricEQ[15];
    output.rtpc_id = 0;
    output.byte_offset = 0;
    auto& lfe = params.back();
    lfe = kParametricEQ[16];
    lfe.rtpc_id = 1;
    lfe.byte_offset = 4;
    return params;
}();

constexpr auto kMeter2025 = [] {
    auto params = kMeter2023;
    // Byte offsets and AudioEnginePropertyIDs in the serialized AkMeterFX block.
    constexpr std::array ids{101, 103, 104, 105, 102, 4, 0, 1, 3, -1};
    constexpr std::array offsets{12, 20, 24, 28, 16, 7, 0, 1, 6, 8};
    static_assert(ids.size() == params.size() && offsets.size() == params.size());
    for (std::size_t i = 0; i < params.size(); ++i) {
        params[i].rtpc_id = static_cast<std::int16_t>(ids[i]);
        params[i].byte_offset = offsets[i];
    }
    return params;
}();

// Wwise 2026.1 (v176) inserts fInputGain at offset 8 and appends fGain (id 106) at offset 36 (40 bytes).
constexpr auto kMeter2026 = [] {
    std::array<PluginParam, kMeter2025.size() + 1> params{};
    constexpr std::array offsets{16, 24, 28, 32, 20, 7, 0, 1, 6, 12};
    static_assert(offsets.size() == kMeter2025.size());
    for (std::size_t i = 0; i < kMeter2025.size(); ++i) {
        params[i] = kMeter2025[i];
        params[i].byte_offset = offsets[i];
    }
    params.back() = {"Gain",        ParamKind::Real,          ParamEncoding::F32,
                     0.0f,          106,                      "Gain Offset",
                     "Output Game Parameter", number(-100, 100), true,
                     36,            -1};
    return params;
}();

constexpr PluginParam kCompressorChannelLinkPercentage[] = {
    {"ChannelLinkPercentage", ParamKind::Real, ParamEncoding::F32, 0.0f, 9, "Channel Link Percentage", "",
     number(0, 100), true},
};
// Wwise 2025 inserts ChannelLinkPercentage before ProcessLFE and ChannelLink, then appends
// bSidechainGlobalScope (u8) and uSidechainId (u32) for a 31-byte block (26 bytes is also accepted).
constexpr auto kCompressor2025 = insert_params<5>(kCompressor, kCompressorChannelLinkPercentage);
constexpr auto kExpander2025 = insert_params<5>(kExpander, kCompressorChannelLinkPercentage);

constexpr std::int64_t kMcDsp = 256;
constexpr std::int64_t kIZotope = 259;

constexpr PluginLayout kPlugins[] = {
    {{105, 0, kPluginEffect}, "Wwise Parametric EQ", kParametricEQ, LayoutSource::Built, {}, 0, 168},
    {{105, 0, kPluginEffect}, "Wwise Parametric EQ", kEq2025, LayoutSource::ParametricEQ, {}, 171, 0},
    {{106, 0, kPluginEffect}, "Wwise Delay", kDelay},
    {{108, 0, kPluginEffect}, "Wwise Compressor", kCompressor, LayoutSource::Built, {}, 0, 160},
    {{108, 0, kPluginEffect}, "Wwise Compressor", kCompressor2025, LayoutSource::Prefix, {}, 168, 0},
    {{109, 0, kPluginEffect}, "Wwise Expander", kExpander, LayoutSource::Built, {}, 0, 160},
    {{109, 0, kPluginEffect}, "Wwise Expander", kExpander2025, LayoutSource::Prefix, {}, 168, 0},
    {{110, 0, kPluginEffect}, "Wwise Peak Limiter", kPeakLimiter},
    {{115, 0, kPluginEffect}, "Wwise Matrix Reverb", kMatrixReverb, LayoutSource::MatrixReverb},
    {{118, 0, kPluginEffect}, "Wwise RoomVerb", kRoomVerb},
    {{125, 0, kPluginEffect}, "Wwise Flanger", kFlanger},
    {{126, 0, kPluginEffect}, "Wwise Guitar Distortion", kGuitarDistortion},
    {{127, 0, kPluginEffect}, "Wwise Convolution Reverb", kConvolutionReverb, LayoutSource::Built, {}, 0, 144},
    {{127, 0, kPluginEffect},
     "Wwise Convolution Reverb",
     kConvolutionReverb,
     LayoutSource::Built,
     kConvolution2023Trailer,
     145,
     0},
    {{129, 0, kPluginEffect}, "Wwise Meter", kMeter, LayoutSource::Built, {}, 0, 143},
    {{129, 0, kPluginEffect}, "Wwise Meter", kMeter2023, LayoutSource::Built, {}, 144, 171},
    {{129, 0, kPluginEffect}, "Wwise Meter", kMeter2025, LayoutSource::Meter, {}, 172, 175},
    {{129, 0, kPluginEffect}, "Wwise Meter", kMeter2026, LayoutSource::Meter, {}, 176, 0},
    {{131, 0, kPluginEffect}, "Wwise Tremolo", kTremolo},
    {{135, 0, kPluginEffect}, "Wwise Stereo Delay", kStereoDelay},
    {{136, 0, kPluginEffect}, "Wwise Pitch Shifter", kPitchShifter},
    {{138, 0, kPluginEffect}, "Wwise Harmonizer", kHarmonizer},
    {{139, 0, kPluginEffect}, "Wwise Gain", kGain},
    {{171, 0, kPluginEffect}, "Wwise Reflect", kReflect2019, LayoutSource::Prefix, {}, 0, 141},
    {{103, kMcDsp, kPluginEffect}, "McDSP ML1", kMcDspMl1},
    {{110, kMcDsp, kPluginEffect}, "McDSP FutzBox", kMcDspFutzBox, LayoutSource::Built, {}, 0, 145},
    {{110, kMcDsp, kPluginEffect}, "McDSP FutzBox", kMcDspFutzBox2023, LayoutSource::Built, {}, 146, 0},
    {{9, kIZotope, kPluginEffect}, "iZotope Trash Multiband Distortion", kTrashMultibandDistortion},
    {{100, 0, kPluginSource}, "Wwise Sine", kSine},
    {{101, 0, kPluginSource}, "Wwise Silence", kSilence},
    {{102, 0, kPluginSource}, "Wwise Tone Generator", kToneGenerator},
    {{148, 0, kPluginSource}, "Wwise Synth One", kSynthOne},
    {{200, 0, kPluginSource}, "Wwise Audio Input", kAudioInput},
    {{119, 0, kPluginSource}, "SoundSeed Air Wind", kSoundSeedWind, LayoutSource::Prefix},
    {{120, 0, kPluginSource}, "SoundSeed Air Woosh", kSoundSeedWoosh, LayoutSource::Prefix},
};

double read_value(ParamEncoding encoding, std::span<const std::uint8_t> bytes, bool big_endian) {
    const std::size_t size = encoding_size(encoding);
    std::uint32_t raw = 0;
    for (std::size_t i = 0; i < size; ++i) {
        const std::uint32_t byte = big_endian ? bytes[i] : bytes[size - 1 - i];
        raw = (raw << 8) | byte;
    }
    switch (encoding) {
        case ParamEncoding::F32: return std::bit_cast<float>(raw);
        case ParamEncoding::I32: return static_cast<double>(static_cast<std::int32_t>(raw));
        case ParamEncoding::U32:
        case ParamEncoding::U16:
        case ParamEncoding::U8: return static_cast<double>(raw);
        case ParamEncoding::Flag: return raw != 0 ? 1 : 0;
    }
    return 0;
}

void write_word(std::span<std::uint8_t> bytes, std::uint32_t value, bool big_endian) {
    for (std::size_t i = 0; i < sizeof(value); ++i) {
        const std::size_t shift = big_endian ? (sizeof(value) - 1 - i) * 8 : i * 8;
        bytes[i] = static_cast<std::uint8_t>(value >> shift);
    }
}

bool matches_version(const PluginLayout& plugin, std::uint32_t bank_version) noexcept {
    if (bank_version == 0) {
        return true;
    }
    return (plugin.min_version == 0 || bank_version >= plugin.min_version) &&
           (plugin.max_version == 0 || bank_version <= plugin.max_version);
}

}  // namespace

std::size_t encoding_size(ParamEncoding encoding) noexcept {
    switch (encoding) {
        case ParamEncoding::U8:
        case ParamEncoding::Flag: return 1;
        case ParamEncoding::U16: return 2;
        case ParamEncoding::F32:
        case ParamEncoding::U32:
        case ParamEncoding::I32: return 4;
    }
    return 4;
}

PluginId PluginId::from(std::int64_t fx_id) noexcept {
    return {fx_id >> 16, (fx_id & 0xFFFF) >> 4, fx_id & 0xF};
}

const PluginLayout* plugin_layout(std::int64_t fx_id, std::size_t block_size, std::uint32_t bank_version) noexcept {
    const PluginId id = PluginId::from(fx_id);
    const auto matches_id = [&id](const PluginLayout& plugin) {
        return plugin.id.number == id.number && plugin.id.company == id.company && plugin.id.type == id.type;
    };
    const auto matches = [&](const PluginLayout& plugin) {
        return matches_id(plugin) && matches_version(plugin, bank_version);
    };
    const auto versioned = std::ranges::find_if(kPlugins, matches);
    if (bank_version != 0 && versioned != std::end(kPlugins) &&
        (versioned->source == LayoutSource::ParametricEQ || versioned->source == LayoutSource::Meter)) {
        // Never reinterpret a malformed modern block as an older fixed layout.
        return &*versioned;
    }
    if (block_size != 0) {
        const auto exact = std::ranges::find_if(
            kPlugins, [&](const PluginLayout& plugin) { return matches(plugin) && params_size(plugin) == block_size; });
        if (exact != std::end(kPlugins)) {
            return &*exact;
        }
        const auto exact_any_version = std::ranges::find_if(kPlugins, [&](const PluginLayout& plugin) {
            return matches_id(plugin) && plugin.source != LayoutSource::ParametricEQ &&
                   plugin.source != LayoutSource::Meter && params_size(plugin) == block_size;
        });
        if (exact_any_version != std::end(kPlugins)) {
            return &*exact_any_version;
        }
    }
    return versioned == std::end(kPlugins) ? nullptr : &*versioned;
}

std::size_t params_size(const PluginLayout& plugin) noexcept {
    if (plugin.source == LayoutSource::ParametricEQ) {
        return kEqHeader + kEqBandBytes;
    }
    if (plugin.source == LayoutSource::Meter) {
        return plugin.min_version >= 176 ? 40 : 32;
    }
    std::size_t size = plugin.trailer.size();
    for (const PluginParam& param : plugin.params) {
        size += encoding_size(param.encoding);
    }
    return size;
}

const PluginParam* param_by_rtpc_id(const PluginLayout& plugin, std::int64_t rtpc_id) noexcept {
    const auto found = std::ranges::find_if(plugin.params, [&](const PluginParam& param) {
        return param.rtpc_id >= 0 && param.rtpc_id == rtpc_id;
    });
    return found == plugin.params.end() ? nullptr : &*found;
}

// Wwise Reflect (<= v141) stores a fixed 56-byte prefix followed by eight curves.
// v145+ has different parameter IDs and a 64-byte binary prefix;
// verify the complete curve signature before presenting editable 2019 fields.
bool reflect_2019_block(std::span<const std::uint8_t> block) {
    return reflect_curves(block).has_value();
}

std::vector<const PluginParam*> block_params(const PluginLayout& plugin, std::span<const std::uint8_t> block,
                                             bool big_endian) {
    std::vector<const PluginParam*> params;
    const std::size_t fixed_size = params_size(plugin);
    if (plugin.source == LayoutSource::Unknown || block.size() < fixed_size) {
        return params;
    }
    if (plugin.source == LayoutSource::ParametricEQ) {
        const std::size_t count = block[10];
        if (count == 0 || count > kMaxBands || block.size() != kEqHeader + count * kEqBandBytes ||
            read_value(ParamEncoding::U32, block.subspan(11), big_endian) >= (1u << count) ||
            read_value(ParamEncoding::U32, block.subspan(5), big_endian) != 0 ||
            read_value(ParamEncoding::U32, block.subspan(15), big_endian) != 0) {
            return {};  // Sidechains and dynamic bands require additional parameters.
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto band = block.subspan(kEqHeader + i * kEqBandBytes);
            if (band[0] > 6 || band[1] != 12) {
                return {};  // Unsupported filter type or slope.
            }
            for (const auto& param : plugin.params.subspan(i * kEqControls, kEqControls)) {
                params.push_back(&param);
            }
        }
        for (const auto& param : plugin.params.last(2)) {
            params.push_back(&param);
        }
        return params;
    }
    if (plugin.source == LayoutSource::Meter &&
        (block[0] > 1 || block[1] > 1 || read_value(ParamEncoding::U32, block.subspan(2), big_endian) != 0 ||
         (fixed_size == 40 && read_value(ParamEncoding::U32, block.subspan(8), big_endian) != 0))) {
        return {};  // Custom mixdown and non-zero InputGain are not supported.
    }
    if (plugin.source == LayoutSource::Prefix && plugin.id.number == 171 && plugin.id.company == 0 &&
        (big_endian || !reflect_2019_block(block))) {
        return {};
    }
    if (plugin.source == LayoutSource::Prefix && plugin.id.company == 0 && plugin.id.type == kPluginSource) {
        if (plugin.id.number == 119 && !parse_soundseed_wind(block, big_endian).has_value()) {
            return {};
        }
        if (plugin.id.number == 120 && !parse_soundseed_woosh(block, big_endian).has_value()) {
            return {};
        }
    }
    if (plugin.source == LayoutSource::Prefix && plugin.id.company == 0 && plugin.id.type == kPluginEffect &&
        (plugin.id.number == 108 || plugin.id.number == 109)) {
        if (block.size() != fixed_size &&
            (block.size() != fixed_size + 5 || block[fixed_size] > 1 ||
             read_value(ParamEncoding::U32, block.subspan(fixed_size + 1), big_endian) != 0)) {
            return {};  // Sidechains require a SidechainMix reference.
        }
    }
    std::size_t expected_size = fixed_size;
    std::size_t extra_count = 0;
    if (plugin.source == LayoutSource::MatrixReverb) {
        // Require an exact size so a corrupt/unsupported block is never
        // mistaken for a different number of custom delays.
        const auto delays = static_cast<std::uint32_t>(
            read_value(ParamEncoding::U32, block.subspan(kMatrixDelayCountOffset), big_endian));
        const auto mode = static_cast<std::uint32_t>(
            read_value(ParamEncoding::U32, block.subspan(kMatrixDelayModeOffset), big_endian));
        if (mode == 1) {
            if (std::ranges::find(kNumberOfDelaysChoices, delays, &Choice::value) == std::end(kNumberOfDelaysChoices)) {
                return {};
            }
            extra_count = delays;
            expected_size += extra_count * sizeof(float);
        } else if (mode != 0) {
            return {};
        }
    }
    if (plugin.source != LayoutSource::Prefix && block.size() != expected_size) {
        return {};
    }
    if (!std::ranges::equal(plugin.trailer, block.last(plugin.trailer.size()))) {
        return {};
    }
    params.reserve(plugin.params.size() + extra_count);
    for (const PluginParam& param : plugin.params) {
        params.push_back(&param);
    }
    for (std::size_t i = 0; i < extra_count; ++i) {
        params.push_back(&kMatrixDelayTimes[i]);
    }
    return params;
}

std::optional<std::vector<PluginValue>> decode_params(const PluginLayout& plugin, std::span<const std::uint8_t> block,
                                                      bool big_endian) {
    const auto params = block_params(plugin, block, big_endian);
    if (params.empty()) {
        return std::nullopt;
    }
    std::vector<PluginValue> values;
    std::size_t offset = 0;
    for (const PluginParam* param : params) {
        if (param->byte_offset >= 0) {
            offset = static_cast<std::size_t>(param->byte_offset);
        }
        double value = read_value(param->encoding, block.subspan(offset), big_endian);
        if (param->bit >= 0) {
            value = (static_cast<std::uint32_t>(value) >> param->bit) & 1u;
        }
        values.push_back({param, value});
        offset += encoding_size(param->encoding);
    }
    return values;
}

std::optional<std::vector<std::uint8_t>> resize_matrix_reverb(const PluginLayout& plugin,
                                                              std::span<const std::uint8_t> block,
                                                              std::string_view property, std::int64_t value,
                                                              bool big_endian) {
    if (plugin.source != LayoutSource::MatrixReverb || block_params(plugin, block, big_endian).empty()) {
        return std::nullopt;
    }
    const auto fixed_size = params_size(plugin);
    auto delays =
        static_cast<std::int64_t>(read_value(ParamEncoding::U32, block.subspan(kMatrixDelayCountOffset), big_endian));
    auto mode =
        static_cast<std::int64_t>(read_value(ParamEncoding::U32, block.subspan(kMatrixDelayModeOffset), big_endian));
    if (property == "NumberOfDelays") {
        delays = value;
    } else if (property == "DelayLengthsMode") {
        mode = value;
    } else {
        return std::nullopt;
    }
    if (std::ranges::find(kNumberOfDelaysChoices, delays, &Choice::value) == std::end(kNumberOfDelaysChoices) ||
        std::ranges::find(kDelayLengthsModeChoices, mode, &Choice::value) == std::end(kDelayLengthsModeChoices)) {
        return std::nullopt;
    }

    std::vector<std::uint8_t> result(block.begin(), block.end());
    const auto extra = mode == 1 ? static_cast<std::size_t>(delays) : 0;
    const auto previous = (block.size() - fixed_size) / sizeof(float);
    result.resize(fixed_size + extra * sizeof(float));
    const std::span bytes(result);
    write_word(bytes.subspan(kMatrixDelayCountOffset), static_cast<std::uint32_t>(delays), big_endian);
    write_word(bytes.subspan(kMatrixDelayModeOffset), static_cast<std::uint32_t>(mode), big_endian);
    for (std::size_t i = previous; i < extra; ++i) {
        write_word(bytes.subspan(fixed_size + i * sizeof(float)),
                   std::bit_cast<std::uint32_t>(kMatrixDelayTimes[i].default_value), big_endian);
    }
    return result;
}

}  // namespace wq
