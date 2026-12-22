#pragma once

#include "audio/pcm.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// Wwise "akd " chunk analysis data (loudness normalization and HDR envelope).
// Verified against Wwise 2019.2.14 (waPlugin.dll WriteAnalysisChunk and
// WwiseSoundEngine.dll AkFileParser::Parse / GetAnalyzedEnvelope /
// WavLoudnessAnalysis / WavHdrAnalysis).

namespace wq::audio {

struct WemAnalysisHeader {
    float loudness_gain = 1.0f;
    float downmix_gain = 1.0f;
    std::uint32_t envelope_points = 0;
    float envelope_peak = 0.0f;
};

struct WemEnvelopePoint {
    std::uint32_t position = 0;
    std::uint16_t attenuation = 0;
};

struct WemHdrEnvelope {
    std::vector<WemEnvelopePoint> points;
    float peak_db = 0.0f;
};

// Reads the 16-byte header of the "akd " chunk if present and valid.
std::optional<WemAnalysisHeader> read_wem_analysis_header(std::span<const std::uint8_t> wem);

// Computes Wwise's linear loudness normalization gain targeting -23 LUFS
// (ITU-R BS.1770 K-weighting, 100 ms blocks, 400 ms sliding window,
// -70 dB absolute gate, -10 dB relative gate). Returns 1.0f if silent.
float wem_loudness_normalization_gain(const Pcm& pcm);

// Computes Wwise's HDR RMS envelope points and peak level in dBFS (<= 0.0f).
// Enforces runtime invariants required by CAkSrcBaseEx::GetAnalyzedEnvelope:
// points[0].position == 0, strictly increasing positions with step <= INT32_MAX,
// and peak_db == -min(attenuation).
WemHdrEnvelope wem_hdr_envelope(const Pcm& pcm);

// Builds a recalculated "akd " chunk payload for `pcm` matching the features
// present in `original_wem`'s "akd " chunk. Returns empty if no "akd " is needed.
std::vector<std::uint8_t> akd_chunk_for(std::span<const std::uint8_t> original_wem, const Pcm& pcm);

}  // namespace wq::audio
