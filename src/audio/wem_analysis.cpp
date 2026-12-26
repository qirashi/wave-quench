#include "audio/wem_analysis.h"

#include "audio/bits.h"
#include "audio/riff.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <vector>

namespace wq::audio {
namespace {

constexpr std::size_t kAkdHeaderSize = 16;
constexpr std::size_t kEnvelopePointSize = 6;
constexpr std::size_t kMaxEnvelopePoints = 256;
constexpr std::uint32_t kMaxEnvelopeStep = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());

constexpr double kAbsGatePower = 1e-7;            // -70 dB
constexpr double kRelGateFactor = 0.1;            // -10 dB
constexpr double kLoudnessScale = 0.85290372;     // 10^(-0.691 / 10)
constexpr double kTargetLoudness = 0.070794575;   // 10^(-23 / 20)
constexpr double kSurroundWeight = 1.4125375446;  // 10^(1.5 / 10)

constexpr double kMinAttenuationDb = 0.0;
constexpr double kMaxAttenuationDb = 96.0;
constexpr double kSilenceRms = 1.5848931924611134e-5;  // 10^(-96 / 20)

struct Biquad {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
    double x1 = 0.0;
    double x2 = 0.0;
    double y1 = 0.0;
    double y2 = 0.0;

    double process(double x) noexcept {
        const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }
};

double sanitize_sample(float value) noexcept {
    return std::isfinite(value) ? static_cast<double>(value) : 0.0;
}

Biquad make_pre_filter(double sample_rate) noexcept {
    constexpr double kF0 = 1681.974450955533;
    constexpr double kGainDb = 3.999843853973347;
    constexpr double kQ = 0.7071752369554196;
    const double k = std::tan(std::numbers::pi * kF0 / sample_rate);
    const double vh = std::pow(10.0, kGainDb / 20.0);
    const double vb = std::pow(vh, 0.4996667741545416);
    const double a0 = 1.0 + k / kQ + k * k;
    Biquad f;
    f.b0 = (vh + vb * k / kQ + k * k) / a0;
    f.b1 = 2.0 * (k * k - vh) / a0;
    f.b2 = (vh - vb * k / kQ + k * k) / a0;
    f.a1 = 2.0 * (k * k - 1.0) / a0;
    f.a2 = (1.0 - k / kQ + k * k) / a0;
    return f;
}

Biquad make_rlb_filter(double sample_rate) noexcept {
    constexpr double kF0 = 38.13547087602444;
    constexpr double kQ = 0.5003270373238773;
    const double k = std::tan(std::numbers::pi * kF0 / sample_rate);
    const double a0 = 1.0 + k / kQ + k * k;
    Biquad f;
    f.b0 = 1.0 / a0;
    f.b1 = -2.0 / a0;
    f.b2 = 1.0 / a0;
    f.a1 = 2.0 * (k * k - 1.0) / a0;
    f.a2 = (1.0 - k / kQ + k * k) / a0;
    return f;
}

std::vector<double> bs1770_channel_weights(const Pcm& pcm) {
    const auto channels = static_cast<std::size_t>(pcm.channels);
    std::vector<double> weights(channels, 1.0);
    if (pcm.channel_mask && *pcm.channel_mask != 0) {
        const std::uint32_t mask = *pcm.channel_mask;
        std::size_t idx = 0;
        for (std::uint32_t bit = 1; bit != 0 && idx < channels; bit <<= 1) {
            if ((mask & bit) == 0) {
                continue;
            }
            if (bit == 0x8u) {
                weights[idx] = 0.0;
            } else if (bit == 0x10u || bit == 0x20u || bit == 0x200u || bit == 0x400u) {
                weights[idx] = kSurroundWeight;
            } else {
                weights[idx] = 1.0;
            }
            ++idx;
        }
    } else if (channels == 6) {
        // Standard 5.1 WAV order: L, R, C, LFE, BL, BR.
        weights = {1.0, 1.0, 1.0, 0.0, kSurroundWeight, kSurroundWeight};
    }
    return weights;
}

std::uint16_t rms_to_attenuation_db(double rms) noexcept {
    if (!std::isfinite(rms) || rms <= kSilenceRms) {
        return static_cast<std::uint16_t>(kMaxAttenuationDb);
    }
    const double db = 20.0 * std::log10(rms);
    const double att = std::clamp(std::floor(-db), kMinAttenuationDb, kMaxAttenuationDb);
    return static_cast<std::uint16_t>(att);
}

void rdp_mark(std::span<const WemEnvelopePoint> pts, std::size_t first, std::size_t last, double tolerance,
              std::vector<bool>& keep) {
    if (last <= first + 1) {
        return;
    }
    const double x0 = static_cast<double>(pts[first].position);
    const double y0 = static_cast<double>(pts[first].attenuation);
    const double dx = static_cast<double>(pts[last].position) - x0;
    const double dy = static_cast<double>(pts[last].attenuation) - y0;

    double max_err = -1.0;
    std::size_t split = first;
    for (std::size_t i = first + 1; i < last; ++i) {
        const double t = dx > 0.0 ? (static_cast<double>(pts[i].position) - x0) / dx : 0.0;
        const double interp = y0 + t * dy;
        const double err = std::abs(static_cast<double>(pts[i].attenuation) - interp);
        if (err > max_err) {
            max_err = err;
            split = i;
        }
    }
    if (max_err > tolerance && split > first && split < last) {
        keep[split] = true;
        rdp_mark(pts, first, split, tolerance, keep);
        rdp_mark(pts, split, last, tolerance, keep);
    }
}

std::vector<WemEnvelopePoint> simplify_envelope(std::span<const WemEnvelopePoint> raw, std::size_t peak_idx) {
    if (raw.size() <= 2) {
        return {raw.begin(), raw.end()};
    }
    double tolerance = 1.0;
    std::vector<WemEnvelopePoint> out;
    std::vector<bool> keep(raw.size(), false);
    for (int iter = 0; iter < 32; ++iter) {
        std::fill(keep.begin(), keep.end(), false);
        keep.front() = true;
        keep.back() = true;
        keep[peak_idx] = true;
        if (peak_idx > 0) {
            rdp_mark(raw, 0, peak_idx, tolerance, keep);
        }
        if (peak_idx + 1 < raw.size()) {
            rdp_mark(raw, peak_idx, raw.size() - 1, tolerance, keep);
        }
        out.clear();
        for (std::size_t i = 0; i < raw.size(); ++i) {
            if (keep[i]) {
                out.push_back(raw[i]);
            }
        }
        if (out.size() <= kMaxEnvelopePoints) {
            return out;
        }
        tolerance *= 1.5;
    }

    // Hard fallback cap: keep first, peak, last, and evenly spaced samples.
    std::fill(keep.begin(), keep.end(), false);
    keep.front() = true;
    keep.back() = true;
    keep[peak_idx] = true;
    const std::size_t budget = kMaxEnvelopePoints - 3;
    for (std::size_t k = 1; k <= budget; ++k) {
        const std::size_t idx = (k * (raw.size() - 1)) / (budget + 1);
        keep[idx] = true;
    }
    out.clear();
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (keep[i]) {
            out.push_back(raw[i]);
        }
    }
    return out;
}

std::vector<WemEnvelopePoint> enforce_envelope_invariants(std::vector<WemEnvelopePoint> points) {
    if (points.empty()) {
        return {{0, static_cast<std::uint16_t>(kMaxAttenuationDb)}};
    }
    // Merge duplicate positions keeping the minimum attenuation (loudest point).
    std::vector<WemEnvelopePoint> unique;
    unique.reserve(points.size());
    for (const auto& pt : points) {
        if (!unique.empty() && pt.position == unique.back().position) {
            unique.back().attenuation = std::min(unique.back().attenuation, pt.attenuation);
        } else if (unique.empty() || pt.position > unique.back().position) {
            unique.push_back(pt);
        }
    }
    unique.front().position = 0;

    // Split any adjacent step larger than INT32_MAX (runtime casts delta to signed int).
    std::vector<WemEnvelopePoint> result;
    result.reserve(unique.size());
    result.push_back(unique.front());
    for (std::size_t i = 1; i < unique.size(); ++i) {
        const auto& prev = result.back();
        const auto& next = unique[i];
        if (next.position - prev.position > kMaxEnvelopeStep) {
            const std::uint32_t mid_pos = prev.position + (next.position - prev.position) / 2;
            const std::uint16_t mid_att =
                static_cast<std::uint16_t>((static_cast<unsigned>(prev.attenuation) + next.attenuation) / 2);
            result.push_back({mid_pos, mid_att});
        }
        result.push_back(next);
    }
    return result;
}

}  // namespace

std::optional<WemAnalysisHeader> read_wem_analysis_header(std::span<const std::uint8_t> wem) {
    const auto payload = riff_chunk(wem, "akd ");
    if (!payload || payload->size() < kAkdHeaderSize) {
        return std::nullopt;
    }
    WemAnalysisHeader header;
    header.loudness_gain = std::bit_cast<float>(u32_at(*payload, 0));
    header.downmix_gain = std::bit_cast<float>(u32_at(*payload, 4));
    header.envelope_points = u32_at(*payload, 8);
    header.envelope_peak = std::bit_cast<float>(u32_at(*payload, 12));
    if (!std::isfinite(header.loudness_gain) || !std::isfinite(header.downmix_gain) ||
        !std::isfinite(header.envelope_peak)) {
        return std::nullopt;
    }
    const std::size_t max_points = (payload->size() - kAkdHeaderSize) / kEnvelopePointSize;
    if (header.envelope_points > max_points) {
        return std::nullopt;
    }
    return header;
}

float wem_loudness_normalization_gain(const Pcm& pcm) {
    if (pcm.channels <= 0 || pcm.sample_rate <= 0 || pcm.frames() == 0) {
        return 1.0f;
    }
    const auto channels = static_cast<std::size_t>(pcm.channels);
    const std::size_t frames = pcm.frames();
    const double sr = static_cast<double>(pcm.sample_rate);
    const bool use_pre = pcm.sample_rate > 3450;
    const bool use_rlb = pcm.sample_rate > 80;

    std::vector<Biquad> pre(channels);
    std::vector<Biquad> rlb(channels);
    if (use_pre) {
        const Biquad proto = make_pre_filter(sr);
        std::ranges::fill(pre, proto);
    }
    if (use_rlb) {
        const Biquad proto = make_rlb_filter(sr);
        std::ranges::fill(rlb, proto);
    }
    const auto weights = bs1770_channel_weights(pcm);
    const std::size_t block_len = static_cast<std::size_t>(std::max<long long>(1, std::llround(0.1 * sr)));

    std::array<double, 8> ring{};
    std::size_t block_idx = 0;
    std::vector<double> passed;
    double mean_pass = 0.0;

    for (std::size_t start = 0; start < frames; start += block_len) {
        const std::size_t end = std::min(frames, start + block_len);
        double z = 0.0;
        for (std::size_t c = 0; c < channels; ++c) {
            const double w = weights[c];
            double sum_sq = 0.0;
            for (std::size_t i = start; i < end; ++i) {
                double x = sanitize_sample(pcm.samples[i * channels + c]);
                if (use_pre) {
                    x = pre[c].process(x);
                }
                if (use_rlb) {
                    x = rlb[c].process(x);
                }
                sum_sq += x * x;
            }
            if (w > 0.0) {
                z += w * (sum_sq / static_cast<double>(block_len));
            }
        }
        const double quarter = z * 0.25;
        const std::size_t v11 = block_idx + 1;
        ring[(v11 + 2) & 7u] = 0.0;
        ring[(v11 - 1) & 7u] += quarter;
        ring[v11 & 7u] += quarter;
        ring[(v11 + 1) & 7u] += quarter;
        ring[(v11 + 2) & 7u] += quarter;
        const double val = ring[(v11 - 1) & 7u];
        if (val > kAbsGatePower) {
            passed.push_back(val);
            mean_pass += val;
        }
        ++block_idx;
    }

    if (passed.empty()) {
        return 1.0f;
    }
    mean_pass /= static_cast<double>(passed.size());
    const double rel_gate = mean_pass * kRelGateFactor;
    if (rel_gate <= kAbsGatePower) {
        return 1.0f;
    }
    double sum_kept = 0.0;
    std::size_t count_kept = 0;
    for (const double val : passed) {
        if (val > rel_gate) {
            sum_kept += val;
            ++count_kept;
        }
    }
    if (count_kept == 0) {
        return 1.0f;
    }
    const double z_final = sum_kept / static_cast<double>(count_kept);
    if (z_final <= kAbsGatePower) {
        return 1.0f;
    }
    const double l_lin = std::sqrt(z_final * kLoudnessScale);
    return static_cast<float>(kTargetLoudness / l_lin);
}

WemHdrEnvelope wem_hdr_envelope(const Pcm& pcm) {
    if (pcm.channels <= 0 || pcm.sample_rate <= 0 || pcm.frames() == 0) {
        return {{{0, static_cast<std::uint16_t>(kMaxAttenuationDb)}}, -static_cast<float>(kMaxAttenuationDb)};
    }
    const auto channels = static_cast<std::size_t>(pcm.channels);
    const std::size_t frames = pcm.frames();
    std::size_t half_win = static_cast<std::size_t>(static_cast<float>(pcm.sample_rate) * 0.005f);
    if (half_win == 0) {
        half_win = frames;
    }
    if ((half_win & 1u) != 0) {
        ++half_win;
    }
    const std::size_t num_blocks = (frames + half_win - 1) / half_win;
    std::vector<double> ms(num_blocks * channels, 0.0);
    for (std::size_t b = 0; b < num_blocks; ++b) {
        const std::size_t s0 = b * half_win;
        const std::size_t s1 = std::min(frames, s0 + half_win);
        for (std::size_t c = 0; c < channels; ++c) {
            double acc = 0.0;
            for (std::size_t i = s0; i < s1; ++i) {
                const double x = sanitize_sample(pcm.samples[i * channels + c]);
                acc += x * x;
            }
            ms[b * channels + c] = acc / static_cast<double>(half_win);
        }
    }

    const std::size_t n_out = (num_blocks + 1) / 2;
    const std::size_t n_pairs = num_blocks / 2;
    std::array<std::vector<double>, 2> buf{std::vector<double>(channels, 0.0), std::vector<double>(channels, 0.0)};
    std::size_t toggle = 0;
    double scale = 0.5;
    std::size_t idx = 0;

    std::vector<WemEnvelopePoint> raw;
    raw.reserve(n_out);
    const std::uint64_t step = static_cast<std::uint64_t>(2) * static_cast<std::uint64_t>(half_win);

    for (std::size_t k = 0; k < n_pairs; ++k) {
        auto& cur = buf[toggle];
        auto& nxt = buf[toggle ^ 1u];
        for (std::size_t c = 0; c < channels; ++c) {
            const double v = ms[idx * channels + c];
            cur[c] += v;
            nxt[c] = v;
        }
        ++idx;
        for (std::size_t c = 0; c < channels; ++c) {
            const double v = ms[idx * channels + c];
            cur[c] += v;
            nxt[c] += v;
        }
        ++idx;
        const double max_ms = *std::ranges::max_element(cur);
        const double rms = std::sqrt(std::max(0.0, max_ms * scale));
        scale = 0.25;
        const auto pos = static_cast<std::uint32_t>(
            std::min<std::uint64_t>(static_cast<std::uint64_t>(k) * step, std::numeric_limits<std::uint32_t>::max()));
        raw.push_back({pos, rms_to_attenuation_db(rms)});
        toggle ^= 1u;
    }

    if (n_pairs < n_out) {
        auto& cur = buf[toggle];
        for (std::size_t c = 0; c < channels; ++c) {
            cur[c] += ms[idx * channels + c];
        }
        const double tail_scale = n_pairs == 0 ? 1.0 : 0.333;
        const double max_ms = *std::ranges::max_element(cur);
        const double rms = std::sqrt(std::max(0.0, max_ms * tail_scale));
        const auto pos = static_cast<std::uint32_t>(std::min<std::uint64_t>(static_cast<std::uint64_t>(n_pairs) * step,
                                                                            std::numeric_limits<std::uint32_t>::max()));
        raw.push_back({pos, rms_to_attenuation_db(rms)});
    }

    std::size_t peak_idx = 0;
    for (std::size_t i = 1; i < raw.size(); ++i) {
        if (raw[i].attenuation < raw[peak_idx].attenuation) {
            peak_idx = i;
        }
    }

    auto points = enforce_envelope_invariants(simplify_envelope(raw, peak_idx));
    std::uint16_t min_att = points.front().attenuation;
    for (const auto& pt : points) {
        min_att = std::min(min_att, pt.attenuation);
    }
    return {std::move(points), -static_cast<float>(min_att)};
}

std::vector<std::uint8_t> akd_chunk_for(std::span<const std::uint8_t> original_wem, const Pcm& pcm) {
    const auto header = read_wem_analysis_header(original_wem);
    if (!header) {
        return {};
    }
    const bool has_envelope = header->envelope_points > 0;
    const bool has_loudness = std::abs(header->loudness_gain - 1.0f) > 1e-6f ||
                              (!has_envelope && std::abs(header->downmix_gain - 1.0f) <= 1e-6f);
    if (!has_envelope && !has_loudness) {
        return {};
    }
    const float loudness_gain = has_loudness ? wem_loudness_normalization_gain(pcm) : 1.0f;
    const float downmix_gain = 1.0f;
    WemHdrEnvelope envelope;
    if (has_envelope) {
        envelope = wem_hdr_envelope(pcm);
    }

    std::vector<std::uint8_t> payload;
    payload.reserve(kAkdHeaderSize + envelope.points.size() * kEnvelopePointSize);
    ByteWriter out(payload);
    out.u32(std::bit_cast<std::uint32_t>(loudness_gain));
    out.u32(std::bit_cast<std::uint32_t>(downmix_gain));
    out.u32(static_cast<std::uint32_t>(envelope.points.size()));
    out.u32(std::bit_cast<std::uint32_t>(has_envelope ? envelope.peak_db : 0.0f));
    for (const auto& pt : envelope.points) {
        out.u32(pt.position);
        out.u16(pt.attenuation);
    }
    return payload;
}

}  // namespace wq::audio
