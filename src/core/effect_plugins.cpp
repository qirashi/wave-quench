#include "core/effect_plugins.hpp"

#include <algorithm>
#include <bit>

namespace wwtools {
namespace {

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

constexpr EffectPlugin kPlugins[] = {
    {105, "Wwise Parametric EQ", kParametricEQ},
    {108, "Wwise Compressor", kCompressor},
    {110, "Wwise Peak Limiter", kPeakLimiter},
    {118, "Wwise RoomVerb", kRoomVerb},
    {125, "Wwise Flanger", kFlanger},
    {129, "Wwise Meter", kMeter},
    {131, "Wwise Tremolo", kTremolo},
    {135, "Wwise Stereo Delay", kStereoDelay},
    {139, "Wwise Gain", kGain},
};

constexpr std::int64_t kTypeEffect = 3;

std::size_t encoding_size(ParamEncoding encoding) noexcept {
    return encoding == ParamEncoding::U8 ? 1 : 4;
}

double read_value(ParamEncoding encoding, std::span<const std::uint8_t> bytes) {
    // Banks are little-endian on every platform these plugins are read for.
    std::uint32_t raw = 0;
    for (std::size_t i = 0; i < encoding_size(encoding); ++i) {
        raw |= static_cast<std::uint32_t>(bytes[i]) << (8 * i);
    }
    switch (encoding) {
        case ParamEncoding::F32: return std::bit_cast<float>(raw);
        case ParamEncoding::U32:
        case ParamEncoding::U8: return static_cast<double>(raw);
    }
    return 0;
}

}  // namespace

PluginId PluginId::from(std::int64_t fx_id) noexcept {
    return {fx_id >> 16, (fx_id & 0xFFFF) >> 4, fx_id & 0xF};
}

const EffectPlugin* effect_plugin(std::int64_t fx_id) noexcept {
    const PluginId id = PluginId::from(fx_id);
    if (id.company != 0 || id.type != kTypeEffect) {
        return nullptr;
    }
    const auto found = std::ranges::find(kPlugins, id.number, &EffectPlugin::number);
    return found == std::end(kPlugins) ? nullptr : &*found;
}

std::size_t params_size(const EffectPlugin& plugin) noexcept {
    std::size_t size = 0;
    for (const PluginParam& param : plugin.params) {
        size += encoding_size(param.encoding);
    }
    return size;
}

const PluginParam* param_by_rtpc_id(const EffectPlugin& plugin, std::int64_t rtpc_id) noexcept {
    const auto found = std::ranges::find_if(plugin.params, [&](const PluginParam& param) {
        return param.rtpc_id >= 0 && param.rtpc_id == rtpc_id;
    });
    return found == plugin.params.end() ? nullptr : &*found;
}

std::optional<std::vector<PluginValue>> decode_params(const EffectPlugin& plugin,
                                                      std::span<const std::uint8_t> block) {
    if (block.size() != params_size(plugin)) {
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
