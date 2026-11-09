#include "core/plugin_layouts.h"

#include <algorithm>
#include <bit>

namespace wwtools {
namespace {

// ---- Effects built with Wwise 2019.2.9, one property changed at a time

// Wwise Gain: 8 bytes.
constexpr PluginParam kGain[] = {
    {"FullBandGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 0},
    {"LFEGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 1},
};

// Wwise Meter: 27 bytes.
constexpr PluginParam kMeter[] = {
    {"AttackTime", ParamKind::Real, ParamEncoding::F32, 0.0f, 0},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 1},
    {"Min", ParamKind::Real, ParamEncoding::F32, -48.0f, 4},
    {"Max", ParamKind::Real, ParamEncoding::F32, 0.0f, 5},
    {"Hold", ParamKind::Real, ParamEncoding::F32, 0.0f, 6},
    {"MeterMode", ParamKind::Int, ParamEncoding::U8, 0.0f, 2},
    {"MeterScope", ParamKind::Int, ParamEncoding::U8, 0.0f, 8},
    {"ApplyDownstreamVolume", ParamKind::Bool, ParamEncoding::U8, 0.0f, 7},
    {"", ParamKind::GameParameter, ParamEncoding::U32, 0.0f, -1},  // output game parameter (PluginData)
};

// Wwise Parametric EQ: 56 bytes.
constexpr PluginParam kParametricEQ[] = {
    {"FilterTypeBand1", ParamKind::Int, ParamEncoding::U32, 4.0f, 0},
    {"GainBand1", ParamKind::Real, ParamEncoding::F32, 0.0f, 1},
    {"FrequencyBand1", ParamKind::Real, ParamEncoding::F32, 100.0f, 2},
    {"QFactorBand1", ParamKind::Real, ParamEncoding::F32, 1.0f, 3},
    {"OnOffBand1", ParamKind::Bool, ParamEncoding::U8, 1.0f, 4},
    {"FilterTypeBand2", ParamKind::Int, ParamEncoding::U32, 6.0f, 5},
    {"GainBand2", ParamKind::Real, ParamEncoding::F32, 0.0f, 6},
    {"FrequencyBand2", ParamKind::Real, ParamEncoding::F32, 1000.0f, 7},
    {"QFactorBand2", ParamKind::Real, ParamEncoding::F32, 1.0f, 8},
    {"OnOffBand2", ParamKind::Bool, ParamEncoding::U8, 1.0f, 9},
    {"FilterTypeBand3", ParamKind::Int, ParamEncoding::U32, 5.0f, 10},
    {"GainBand3", ParamKind::Real, ParamEncoding::F32, 0.0f, 11},
    {"FrequencyBand3", ParamKind::Real, ParamEncoding::F32, 12000.0f, 12},
    {"QFactorBand3", ParamKind::Real, ParamEncoding::F32, 1.0f, 13},
    {"OnOffBand3", ParamKind::Bool, ParamEncoding::U8, 1.0f, 14},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 15},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 16},
};

// Wwise Stereo Delay: 62 bytes.
constexpr PluginParam kStereoDelay[] = {
    {"LeftInputType", ParamKind::Int, ParamEncoding::U32, 0.0f, 9},
    {"LeftDelayTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 10},
    {"LeftFeedback", ParamKind::Real, ParamEncoding::F32, -12.0f, 11},
    {"LeftCrossfeed", ParamKind::Real, ParamEncoding::F32, -12.0f, 12},
    {"RightInputType", ParamKind::Int, ParamEncoding::U32, 0.0f, 13},
    {"RightDelayTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 14},
    {"RightFeedback", ParamKind::Real, ParamEncoding::F32, -12.0f, 15},
    {"RightCrossfeed", ParamKind::Real, ParamEncoding::F32, -12.0f, 16},
    {"FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 5},
    {"FilterGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 6},
    {"FilterFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 7},
    {"FilterQFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 8},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 2},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 3},
    {"FrontRearBalance", ParamKind::Real, ParamEncoding::F32, -100.0f, 4},
    {"EnableFeedback", ParamKind::Bool, ParamEncoding::U8, 0.0f, 1},
    {"EnableCrossFeed", ParamKind::Bool, ParamEncoding::U8, 0.0f, 0},
};

// Wwise RoomVerb: 186 bytes.
constexpr PluginParam kRoomVerb[] = {
    {"DecayTime", ParamKind::Real, ParamEncoding::F32, 1.2f, 10},
    {"HFDamping", ParamKind::Real, ParamEncoding::F32, 2.25f, 11},
    {"Diffusion", ParamKind::Real, ParamEncoding::F32, 100.0f, 15},
    {"StereoWidth", ParamKind::Real, ParamEncoding::F32, 180.0f, 16},
    {"Filter1Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 23},
    {"Filter1Freq", ParamKind::Real, ParamEncoding::F32, 100.0f, 24},
    {"Filter1Q", ParamKind::Real, ParamEncoding::F32, 1.0f, 25},
    {"Filter2Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 28},
    {"Filter2Freq", ParamKind::Real, ParamEncoding::F32, 1000.0f, 29},
    {"Filter2Q", ParamKind::Real, ParamEncoding::F32, 1.0f, 30},
    {"Filter3Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 33},
    {"Filter3Freq", ParamKind::Real, ParamEncoding::F32, 10000.0f, 34},
    {"Filter3Q", ParamKind::Real, ParamEncoding::F32, 1.0f, 35},
    {"FrontLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 50},
    {"RearLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 51},
    {"CenterLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 52},
    {"LFELevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 53},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 60},
    {"ERLevel", ParamKind::Real, ParamEncoding::F32, -20.0f, 61},
    {"ReverbLevel", ParamKind::Real, ParamEncoding::F32, -20.0f, 62},
    {"EnableEarlyReflections", ParamKind::Bool, ParamEncoding::U8, 1.0f, 4},
    {"ERPattern", ParamKind::Int, ParamEncoding::U32, 23.0f, 0},
    {"PreDelay", ParamKind::Real, ParamEncoding::F32, 25.0f, 1},
    {"RoomSize", ParamKind::Real, ParamEncoding::F32, 0.0f, 2},
    {"ERFrontBackDelay", ParamKind::Real, ParamEncoding::F32, 0.0f, 3},
    {"Density", ParamKind::Real, ParamEncoding::F32, 80.0f, 12},
    {"RoomShape", ParamKind::Real, ParamEncoding::F32, 100.0f, 13},
    {"Quality", ParamKind::Int, ParamEncoding::U32, 8.0f, 14},
    {"EnableToneControls", ParamKind::Bool, ParamEncoding::U8, 0.0f, 20},
    {"Filter1InsertPos", ParamKind::Int, ParamEncoding::U32, 3.0f, 21},
    {"Filter1Curve", ParamKind::Int, ParamEncoding::U32, 0.0f, 22},
    {"Filter2InsertPos", ParamKind::Int, ParamEncoding::U32, 3.0f, 26},
    {"Filter2Curve", ParamKind::Int, ParamEncoding::U32, 1.0f, 27},
    {"Filter3InsertPos", ParamKind::Int, ParamEncoding::U32, 3.0f, 31},
    {"Filter3Curve", ParamKind::Int, ParamEncoding::U32, 2.0f, 32},
    {"InputCenterLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 40},
    {"InputLFELevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 41},
    {"DensityDelayMin", ParamKind::Real, ParamEncoding::F32, 8.0f, 100},
    {"DensityDelayMax", ParamKind::Real, ParamEncoding::F32, 50.0f, 101},
    {"DensityDelayRdmPerc", ParamKind::Real, ParamEncoding::F32, 2.0f, 102},
    {"RoomShapeMin", ParamKind::Real, ParamEncoding::F32, 0.1f, 103},
    {"RoomShapeMax", ParamKind::Real, ParamEncoding::F32, 0.8f, 104},
    {"DiffusionDelayScalePerc", ParamKind::Real, ParamEncoding::F32, 66.0f, 105},
    {"DiffusionDelayMax", ParamKind::Real, ParamEncoding::F32, 15.0f, 106},
    {"DiffusionDelayRdmPerc", ParamKind::Real, ParamEncoding::F32, 5.0f, 107},
    {"DCFilterCutFreq", ParamKind::Real, ParamEncoding::F32, 40.0f, 108},
    {"ReverbUnitInputDelay", ParamKind::Real, ParamEncoding::F32, 100.0f, 109},
    {"ReverbUnitInputDelayRmdPerc", ParamKind::Real, ParamEncoding::F32, 50.0f, 110},
};

// Wwise Flanger: 59 bytes.
constexpr PluginParam kFlanger[] = {
    {"DelayTime", ParamKind::Real, ParamEncoding::F32, 5.0f, 0},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, 1.0f, 5},
    {"FeedForwardLevel", ParamKind::Real, ParamEncoding::F32, 1.0f, 6},
    {"FeedBackLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 7},
    {"ModDepth", ParamKind::Real, ParamEncoding::F32, 50.0f, 10},
    {"ModFrequency", ParamKind::Real, ParamEncoding::F32, 1.0f, 9},
    {"ModWaveform", ParamKind::Int, ParamEncoding::U32, 0.0f, 8},
    {"ModSmoothing", ParamKind::Real, ParamEncoding::F32, 0.0f, 18},
    {"ModPWM", ParamKind::Real, ParamEncoding::F32, 50.0f, 19},
    {"ModPhaseOffset", ParamKind::Real, ParamEncoding::F32, 0.0f, 20},
    {"ModPhaseMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 21},
    {"ModPhaseSpread", ParamKind::Real, ParamEncoding::F32, 0.0f, 22},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 16},
    {"WetDryMix", ParamKind::Real, ParamEncoding::F32, 100.0f, 1},
    {"EnableLFO", ParamKind::Bool, ParamEncoding::U8, 1.0f, 14},
    {"ProcessCenter", ParamKind::Bool, ParamEncoding::U8, 0.0f, 17},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 0.0f, 2},
};

// Wwise Compressor: 22 bytes.
constexpr PluginParam kCompressor[] = {
    {"Threshold", ParamKind::Real, ParamEncoding::F32, 0.0f, 0},
    {"Ratio", ParamKind::Real, ParamEncoding::F32, 1.5f, 1},
    {"AttackTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 2},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 3},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 5},
    {"ChannelLink", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6},
};

// Wwise Peak Limiter: 22 bytes.
constexpr PluginParam kPeakLimiter[] = {
    {"Threshold", ParamKind::Real, ParamEncoding::F32, 0.0f, 0},
    {"Ratio", ParamKind::Real, ParamEncoding::F32, 10.0f, 1},
    {"LookAhead", ParamKind::Real, ParamEncoding::F32, 0.01f, 2},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 3},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 5},
    {"ChannelLink", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6},
};

// Wwise Tremolo: 38 bytes.
constexpr PluginParam kTremolo[] = {
    {"ModDepth", ParamKind::Real, ParamEncoding::F32, 100.0f, 1},
    {"ModFrequency", ParamKind::Real, ParamEncoding::F32, 1.0f, 2},
    {"ModWaveform", ParamKind::Int, ParamEncoding::U32, 0.0f, 3},
    {"ModSmoothing", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"ModPWM", ParamKind::Real, ParamEncoding::F32, 50.0f, 5},
    {"ModPhaseOffset", ParamKind::Real, ParamEncoding::F32, 0.0f, 6},
    {"ModPhaseMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 7},
    {"ModPhaseSpread", ParamKind::Real, ParamEncoding::F32, 0.0f, 8},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 9},
    {"ProcessCenter", ParamKind::Bool, ParamEncoding::U8, 1.0f, 10},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 11},
};

// Wwise Delay: 18 bytes.
constexpr PluginParam kDelay[] = {
    {"DelayTime", ParamKind::Real, ParamEncoding::F32, 0.5f, 0},
    {"Feedback", ParamKind::Real, ParamEncoding::F32, 15.0f, 1},
    {"WetDryMix", ParamKind::Real, ParamEncoding::F32, 25.0f, 2},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 3},
    {"FeedbackEnabled", ParamKind::Bool, ParamEncoding::U8, 1.0f, 4},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 5},
};

// Wwise Expander: 22 bytes.
constexpr PluginParam kExpander[] = {
    {"Threshold", ParamKind::Real, ParamEncoding::F32, -40.0f, 0},
    {"Ratio", ParamKind::Real, ParamEncoding::F32, 3.0f, 1},
    {"AttackTime", ParamKind::Real, ParamEncoding::F32, 0.1f, 2},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.01f, 3},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 5},
    {"ChannelLink", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6},
};

// Wwise Matrix Reverb: 29 bytes with the default delay lengths. Custom
// lengths add NumberOfDelays floats (DelayTime1…) after the mode; the game
// has none, such a block isn't decoded.
constexpr PluginParam kMatrixReverb[] = {
    {"ReverbTime", ParamKind::Real, ParamEncoding::F32, 4.0f, 0},
    {"HFRatio", ParamKind::Real, ParamEncoding::F32, 2.0f, 1},
    {"NumberOfDelays", ParamKind::Int, ParamEncoding::U32, 8.0f, 2},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 3},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, -35.0f, 4},
    {"PreDelay", ParamKind::Real, ParamEncoding::F32, 0.0f, 5},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6},
    {"DelayLengthsMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 7},
};

// Wwise Guitar Distortion: 126 bytes; a pre and a post EQ of three bands.
constexpr PluginParam kGuitarDistortion[] = {
    {"PreEQBand1FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 0},
    {"PreEQBand1Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 1},
    {"PreEQBand1Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 2},
    {"PreEQBand1QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 3},
    {"PreEQBand1Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 4},
    {"PreEQBand2FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 10},
    {"PreEQBand2Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 11},
    {"PreEQBand2Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 12},
    {"PreEQBand2QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 13},
    {"PreEQBand2Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 14},
    {"PreEQBand3FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 20},
    {"PreEQBand3Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 21},
    {"PreEQBand3Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 22},
    {"PreEQBand3QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 23},
    {"PreEQBand3Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 24},
    {"PostEQBand1FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 30},
    {"PostEQBand1Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 31},
    {"PostEQBand1Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 32},
    {"PostEQBand1QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 33},
    {"PostEQBand1Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 34},
    {"PostEQBand2FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 40},
    {"PostEQBand2Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 41},
    {"PostEQBand2Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 42},
    {"PostEQBand2QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 43},
    {"PostEQBand2Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 44},
    {"PostEQBand3FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 50},
    {"PostEQBand3Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 51},
    {"PostEQBand3Frequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 52},
    {"PostEQBand3QFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 53},
    {"PostEQBand3Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 54},
    {"DistortionType", ParamKind::Int, ParamEncoding::U32, 0.0f, 60},
    {"DistortionDrive", ParamKind::Real, ParamEncoding::F32, 50.0f, 61},
    {"DistortionTone", ParamKind::Real, ParamEncoding::F32, 50.0f, 62},
    {"Rectification", ParamKind::Real, ParamEncoding::F32, 0.0f, 63},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 64},
    {"WetDryMix", ParamKind::Real, ParamEncoding::F32, 100.0f, 65},
};

// Wwise Pitch Shifter: 38 bytes.
constexpr PluginParam kPitchShifter[] = {
    {"Input", ParamKind::Int, ParamEncoding::U32, 0.0f, 0},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, -96.0f, 3},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"DelayTime", ParamKind::Real, ParamEncoding::F32, 50.0f, 5},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 0.0f, 1},
    {"SyncDry", ParamKind::Bool, ParamEncoding::U8, 0.0f, 2},
    {"Pitch", ParamKind::Real, ParamEncoding::F32, 0.0f, 6},
    {"FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 7},
    {"FilterGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 8},
    {"FilterFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 9},
    {"FilterQFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 10},
};

// Wwise Harmonizer: 68 bytes; two voices, then the common properties.
constexpr PluginParam kHarmonizer[] = {
    {"Voice1Enable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 6},
    {"Voice1Pitch", ParamKind::Real, ParamEncoding::F32, 0.0f, 7},
    {"Voice1Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 8},
    {"Voice1FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 9},
    {"Voice1FilterGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 10},
    {"Voice1FilterFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 11},
    {"Voice1FilterQFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 12},
    {"Voice2Enable", ParamKind::Bool, ParamEncoding::U8, 0.0f, 13},
    {"Voice2Pitch", ParamKind::Real, ParamEncoding::F32, 0.0f, 14},
    {"Voice2Gain", ParamKind::Real, ParamEncoding::F32, 0.0f, 15},
    {"Voice2FilterType", ParamKind::Int, ParamEncoding::U32, 0.0f, 16},
    {"Voice2FilterGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 17},
    {"Voice2FilterFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 18},
    {"Voice2FilterQFactor", ParamKind::Real, ParamEncoding::F32, 1.0f, 19},
    {"Input", ParamKind::Int, ParamEncoding::U32, 0.0f, 0},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 3},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"WindowSize", ParamKind::Int, ParamEncoding::U32, 1024.0f, 5},
    {"ProcessLFE", ParamKind::Bool, ParamEncoding::U8, 0.0f, 1},
    {"SyncDry", ParamKind::Bool, ParamEncoding::U8, 1.0f, 2},
};

// ---- Effects whose layout is derived (Wwise without a license won't build them)

// McDSP FutzBox: 139 bytes, the 40 properties in the order of the plugin's
// description (not of their ids): the game's blocks read right only so.
constexpr PluginParam kMcDspFutzBox[] = {
    {"FiltersEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 50},
    {"FiltersLPFSlope", ParamKind::Int, ParamEncoding::U32, 0.0f, 51},
    {"FiltersLPFFreq", ParamKind::Real, ParamEncoding::F32, 18000.0f, 52},
    {"FiltersLPFQ", ParamKind::Real, ParamEncoding::F32, 0.0f, 53},
    {"FiltersHPFSlope", ParamKind::Int, ParamEncoding::U32, 0.0f, 54},
    {"FiltersHPFFreq", ParamKind::Real, ParamEncoding::F32, 40.0f, 55},
    {"FiltersHPFQ", ParamKind::Real, ParamEncoding::F32, 0.0f, 56},
    {"DistortionEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 0},
    {"DistortionMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 1},
    {"DistortionAmount", ParamKind::Real, ParamEncoding::F32, 0.0f, 2},
    {"DistortionIntensity", ParamKind::Real, ParamEncoding::F32, 0.0f, 3},
    {"DistortionRectify", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"EQEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 60},
    {"EQFilterType", ParamKind::Int, ParamEncoding::U32, 1.0f, 61},
    {"EQFreq", ParamKind::Real, ParamEncoding::F32, 1000.0f, 62},
    {"EQQ", ParamKind::Real, ParamEncoding::F32, 0.0f, 63},
    {"EQGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 64},
    {"NoiseEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 70},
    {"NoiseLevel", ParamKind::Real, ParamEncoding::F32, -96.0f, 71},
    {"NoiseLPFFreq", ParamKind::Real, ParamEncoding::F32, 18000.0f, 72},
    {"NoiseHPFFreq", ParamKind::Real, ParamEncoding::F32, 40.0f, 73},
    {"NoiseThresh", ParamKind::Real, ParamEncoding::F32, 0.0f, 74},
    {"NoiseRange", ParamKind::Real, ParamEncoding::F32, -20.0f, 75},
    {"NoiseRecovery", ParamKind::Real, ParamEncoding::F32, 20.0f, 76},
    {"SIMEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 20},
    {"SIMType", ParamKind::Int, ParamEncoding::U32, 0.0f, 21},
    {"SIMTuning", ParamKind::Real, ParamEncoding::F32, 100.0f, 22},
    {"GateEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 10},
    {"GateThreshold", ParamKind::Real, ParamEncoding::F32, -40.0f, 11},
    {"GateRange", ParamKind::Real, ParamEncoding::F32, 0.0f, 12},
    {"GateAttackTime", ParamKind::Real, ParamEncoding::F32, 1.0f, 13},
    {"GateHoldTime", ParamKind::Real, ParamEncoding::F32, 10.0f, 14},
    {"GateReleaseTime", ParamKind::Real, ParamEncoding::F32, 100.0f, 15},
    {"LoFiEnable", ParamKind::Bool, ParamEncoding::U8, 1.0f, 30},
    {"LoFiBitDepthType", ParamKind::Int, ParamEncoding::U32, 0.0f, 31},
    {"LoFiDownSampleIndex", ParamKind::Int, ParamEncoding::U32, 0.0f, 32},
    {"LoFiFilter", ParamKind::Real, ParamEncoding::F32, 0.0f, 33},
    {"InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 40},
    {"OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 41},
    {"Balance", ParamKind::Real, ParamEncoding::F32, 100.0f, 42},
};

// Wwise Convolution Reverb: 56 bytes. Field names of the SDK block match the
// properties; the last value (-60 in the game) is InputThreshold. The impulse
// response is a media of the effect, already processed by Wwise.
constexpr PluginParam kConvolutionReverb[] = {
    {"PreDelay", ParamKind::Real, ParamEncoding::F32, 0.0f, 0},
    {"FrontRearDelay", ParamKind::Real, ParamEncoding::F32, 0.0f, 1},
    {"StereoWidth", ParamKind::Real, ParamEncoding::F32, 180.0f, 2},
    {"InputCenterLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 10},
    {"InputLFELevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 11},
    {"InputStereoWidth", ParamKind::Real, ParamEncoding::F32, 0.0f, 33},
    {"FrontLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 20},
    {"RearLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 21},
    {"CenterLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 22},
    {"LFELevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 23},
    {"DryLevel", ParamKind::Real, ParamEncoding::F32, -96.3f, 30},
    {"WetLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 31},
    {"AlgoTypeSelect", ParamKind::Int, ParamEncoding::U32, 0.0f, 32},
    {"InputThreshold", ParamKind::Real, ParamEncoding::F32, -60.0f, 34},
};

// McDSP ML1: 20 bytes, the properties in the order of their ids.
constexpr PluginParam kMcDspMl1[] = {
    {"Ceiling", ParamKind::Real, ParamEncoding::F32, 0.0f, 0},
    {"Threshold", ParamKind::Real, ParamEncoding::F32, 0.0f, 1},
    {"Knee", ParamKind::Real, ParamEncoding::F32, 0.0f, 2},
    {"Release", ParamKind::Real, ParamEncoding::F32, 10.0f, 3},
    {"Mode", ParamKind::Int, ParamEncoding::U32, 0.0f, 4},
};

// iZotope Trash Multiband Distortion: 152 bytes, the 38 properties in the
// order of their ids (two distortions per band, then the crossovers).
constexpr PluginParam kTrashMultibandDistortion[] = {
    {"Distortion1Band1InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 0},
    {"Distortion1Band1Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 1},
    {"Distortion1Band1Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 2},
    {"Distortion1Band1Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 3},
    {"Distortion1Band1OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"Distortion1Band1Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 5},
    {"Distortion2Band1InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 6},
    {"Distortion2Band1Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 7},
    {"Distortion2Band1Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 8},
    {"Distortion2Band1Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 9},
    {"Distortion2Band1OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 10},
    {"Distortion2Band1Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 11},
    {"Distortion1Band2InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 12},
    {"Distortion1Band2Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 13},
    {"Distortion1Band2Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 14},
    {"Distortion1Band2Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 15},
    {"Distortion1Band2OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 16},
    {"Distortion1Band2Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 17},
    {"Distortion2Band2InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 18},
    {"Distortion2Band2Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 19},
    {"Distortion2Band2Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 20},
    {"Distortion2Band2Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 21},
    {"Distortion2Band2OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 22},
    {"Distortion2Band2Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 23},
    {"Distortion1Band3InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 24},
    {"Distortion1Band3Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 25},
    {"Distortion1Band3Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 26},
    {"Distortion1Band3Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 27},
    {"Distortion1Band3OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 28},
    {"Distortion1Band3Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 29},
    {"Distortion2Band3InputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 30},
    {"Distortion2Band3Overdrive", ParamKind::Real, ParamEncoding::F32, 5.0f, 31},
    {"Distortion2Band3Trash", ParamKind::Real, ParamEncoding::F32, 0.5f, 32},
    {"Distortion2Band3Mix", ParamKind::Real, ParamEncoding::F32, 100.0f, 33},
    {"Distortion2Band3OutputGain", ParamKind::Real, ParamEncoding::F32, 0.0f, 34},
    {"Distortion2Band3Type", ParamKind::Int, ParamEncoding::U32, 0.0f, 35},
    {"MultibandCrossover1", ParamKind::Real, ParamEncoding::F32, 5000.0f, 36},
    {"MultibandCrossover2", ParamKind::Real, ParamEncoding::F32, 10000.0f, 37},
};

// ---- Source plugins (built with Wwise 2019.2.9)

// Wwise Sine: 16 bytes.
constexpr PluginParam kSine[] = {
    {"SineFrequency", ParamKind::Real, ParamEncoding::F32, 440.0f, 0},
    {"SineGain", ParamKind::Real, ParamEncoding::F32, -12.0f, 1},
    {"SineDuration", ParamKind::Real, ParamEncoding::F32, 1.0f, 2},
    {"ChannelMask", ParamKind::Int, ParamEncoding::U32, 4.0f, 3},
};

// Wwise Silence: 12 bytes.
constexpr PluginParam kSilence[] = {
    {"Length", ParamKind::Real, ParamEncoding::F32, 1.0f, 0},
    {"LengthMin", ParamKind::Real, ParamEncoding::F32, 0.0f, 1},
    {"LengthMax", ParamKind::Real, ParamEncoding::F32, 0.0f, 2},
};

// Wwise Tone Generator: 69 bytes.
constexpr PluginParam kToneGenerator[] = {
    {"WaveGain", ParamKind::Real, ParamEncoding::F32, -12.0f, 0},
    {"StartFreq", ParamKind::Real, ParamEncoding::F32, 1000.0f, 1},
    {"StopFreq", ParamKind::Real, ParamEncoding::F32, 1000.0f, 6},
    {"StartFreqRandMin", ParamKind::Real, ParamEncoding::F32, 0.0f, 2},
    {"StartFreqRandMax", ParamKind::Real, ParamEncoding::F32, 0.0f, 3},
    {"SweepFreq", ParamKind::Bool, ParamEncoding::U8, 0.0f, 4},
    {"SweepFreqType", ParamKind::Int, ParamEncoding::U32, 0.0f, 5},
    {"StopFreqRandMin", ParamKind::Real, ParamEncoding::F32, 0.0f, 7},
    {"StopFreqRandMax", ParamKind::Real, ParamEncoding::F32, 0.0f, 8},
    {"WaveType", ParamKind::Int, ParamEncoding::U32, 0.0f, 9},
    {"DurMode", ParamKind::Int, ParamEncoding::U32, 0.0f, 10},
    {"FixDur", ParamKind::Real, ParamEncoding::F32, 1.0f, 11},
    {"AttackTime", ParamKind::Real, ParamEncoding::F32, 0.0f, 12},
    {"DecayTime", ParamKind::Real, ParamEncoding::F32, 0.0f, 13},
    {"SustainTime", ParamKind::Real, ParamEncoding::F32, 1.0f, 14},
    {"SustainLevel", ParamKind::Real, ParamEncoding::F32, -12.0f, 15},
    {"ReleaseTime", ParamKind::Real, ParamEncoding::F32, 0.0f, 16},
    {"ChannelMask", ParamKind::Int, ParamEncoding::U32, 4.0f, 17},
};

// Wwise Synth One: 48 bytes; its bools are 0x00 / 0xFF.
constexpr PluginParam kSynthOne[] = {
    {"FrequencyMode", ParamKind::Int, ParamEncoding::U8, 0.0f, 1},
    {"BaseFrequency", ParamKind::Real, ParamEncoding::F32, 1000.0f, 2},
    {"OperationMode", ParamKind::Int, ParamEncoding::U8, 0.0f, 3},
    {"OutputLevel", ParamKind::Real, ParamEncoding::F32, 0.0f, 4},
    {"NoiseShape", ParamKind::Int, ParamEncoding::U8, 0.0f, 5},
    {"NoiseLevel", ParamKind::Real, ParamEncoding::F32, -96.0f, 6},
    {"FmAmount", ParamKind::Real, ParamEncoding::F32, 0.0f, 17},
    {"OverSampling", ParamKind::Bool, ParamEncoding::Flag, 1.0f, 18},
    {"Osc1Waveform", ParamKind::Int, ParamEncoding::U8, 0.0f, 7},
    {"Osc1Invert", ParamKind::Bool, ParamEncoding::Flag, 0.0f, 11},
    {"Osc1Transpose", ParamKind::Int, ParamEncoding::I32, 0.0f, 8},
    {"Osc1Level", ParamKind::Real, ParamEncoding::F32, -6.0f, 9},
    {"Osc1Pwm", ParamKind::Real, ParamEncoding::F32, 50.0f, 10},
    {"Osc2Waveform", ParamKind::Int, ParamEncoding::U8, 0.0f, 12},
    {"Osc2Invert", ParamKind::Bool, ParamEncoding::Flag, 0.0f, 16},
    {"Osc2Transpose", ParamKind::Int, ParamEncoding::I32, 0.0f, 13},
    {"Osc2Level", ParamKind::Real, ParamEncoding::F32, -6.0f, 14},
    {"Osc2Pwm", ParamKind::Real, ParamEncoding::F32, 50.0f, 15},
};

// Wwise Audio Input: 4 bytes.
constexpr PluginParam kAudioInput[] = {
    {"AudioInputGain", ParamKind::Real, ParamEncoding::F32, -12.0f, 1},
};

constexpr std::int64_t kMcDsp = 256;
constexpr std::int64_t kIZotope = 259;

constexpr PluginLayout kPlugins[] = {
    {{105, 0, kPluginEffect}, "Wwise Parametric EQ", kParametricEQ},
    {{106, 0, kPluginEffect}, "Wwise Delay", kDelay},
    {{108, 0, kPluginEffect}, "Wwise Compressor", kCompressor},
    {{109, 0, kPluginEffect}, "Wwise Expander", kExpander},
    {{110, 0, kPluginEffect}, "Wwise Peak Limiter", kPeakLimiter},
    {{115, 0, kPluginEffect}, "Wwise Matrix Reverb", kMatrixReverb},
    {{118, 0, kPluginEffect}, "Wwise RoomVerb", kRoomVerb},
    {{125, 0, kPluginEffect}, "Wwise Flanger", kFlanger},
    {{126, 0, kPluginEffect}, "Wwise Guitar Distortion", kGuitarDistortion},
    {{127, 0, kPluginEffect}, "Wwise Convolution Reverb", kConvolutionReverb, LayoutSource::Derived},
    {{129, 0, kPluginEffect}, "Wwise Meter", kMeter},
    {{131, 0, kPluginEffect}, "Wwise Tremolo", kTremolo},
    {{135, 0, kPluginEffect}, "Wwise Stereo Delay", kStereoDelay},
    {{136, 0, kPluginEffect}, "Wwise Pitch Shifter", kPitchShifter},
    {{138, 0, kPluginEffect}, "Wwise Harmonizer", kHarmonizer},
    {{139, 0, kPluginEffect}, "Wwise Gain", kGain},
    {{103, kMcDsp, kPluginEffect}, "McDSP ML1", kMcDspMl1, LayoutSource::Derived},
    {{110, kMcDsp, kPluginEffect}, "McDSP FutzBox", kMcDspFutzBox, LayoutSource::Derived},
    {{9, kIZotope, kPluginEffect}, "iZotope Trash Multiband Distortion", kTrashMultibandDistortion,
     LayoutSource::Derived},
    {{100, 0, kPluginSource}, "Wwise Sine", kSine},
    {{101, 0, kPluginSource}, "Wwise Silence", kSilence},
    {{102, 0, kPluginSource}, "Wwise Tone Generator", kToneGenerator},
    {{148, 0, kPluginSource}, "Wwise Synth One", kSynthOne},
    {{200, 0, kPluginSource}, "Wwise Audio Input", kAudioInput},
    // Their block also holds curves; Wwise without a license won't build them.
    {{119, 0, kPluginSource}, "SoundSeed Air Wind", {}, LayoutSource::Unknown},
    {{120, 0, kPluginSource}, "SoundSeed Air Woosh", {}, LayoutSource::Unknown},
};


std::size_t encoding_size(ParamEncoding encoding) noexcept {
    return encoding == ParamEncoding::U8 || encoding == ParamEncoding::Flag ? 1 : 4;
}

double read_value(ParamEncoding encoding, std::span<const std::uint8_t> bytes) {
    // Banks are little-endian on every platform these plugins are read for.
    std::uint32_t raw = 0;
    for (std::size_t i = 0; i < encoding_size(encoding); ++i) {
        raw |= static_cast<std::uint32_t>(bytes[i]) << (8 * i);
    }
    switch (encoding) {
        case ParamEncoding::F32: return std::bit_cast<float>(raw);
        case ParamEncoding::I32: return static_cast<double>(static_cast<std::int32_t>(raw));
        case ParamEncoding::U32:
        case ParamEncoding::U8: return static_cast<double>(raw);
        case ParamEncoding::Flag: return raw != 0 ? 1 : 0;
    }
    return 0;
}

}  // namespace

PluginId PluginId::from(std::int64_t fx_id) noexcept {
    return {fx_id >> 16, (fx_id & 0xFFFF) >> 4, fx_id & 0xF};
}

const PluginLayout* plugin_layout(std::int64_t fx_id) noexcept {
    const PluginId id = PluginId::from(fx_id);
    const auto found = std::ranges::find_if(kPlugins, [&](const PluginLayout& plugin) {
        return plugin.id.number == id.number && plugin.id.company == id.company && plugin.id.type == id.type;
    });
    return found == std::end(kPlugins) ? nullptr : &*found;
}

std::size_t params_size(const PluginLayout& plugin) noexcept {
    std::size_t size = 0;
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

std::optional<std::vector<PluginValue>> decode_params(const PluginLayout& plugin,
                                                      std::span<const std::uint8_t> block) {
    if (plugin.source == LayoutSource::Unknown || block.size() != params_size(plugin)) {
        return std::nullopt;
    }
    std::vector<PluginValue> values;
    std::size_t offset = 0;
    for (const PluginParam& param : plugin.params) {
        values.push_back({&param, read_value(param.encoding, block.subspan(offset))});
        offset += encoding_size(param.encoding);
    }
    return values;
}

}  // namespace wwtools
