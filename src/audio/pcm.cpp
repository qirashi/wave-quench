#include "audio/pcm.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <stdexcept>

namespace wq::audio {
namespace {

constexpr int kZeroCrossings = 24;  // on each side of the filter
constexpr int kTableSteps = 512;    // table points between zero crossings
constexpr double kKaiserBeta = 8.6;
constexpr double kPassband = 0.97;  // of the lower Nyquist frequency

// Modified Bessel function of the first kind, order 0.
double bessel_i0(double x) {
    double sum = 1.0;
    double term = 1.0;
    for (int k = 1; k < 50; ++k) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < sum * 1e-12) {
            break;
        }
    }
    return sum;
}

// sinc(u) * Kaiser window, for u from 0 to kZeroCrossings in zero crossings.
std::vector<double> filter_table() {
    std::vector<double> table(kZeroCrossings * kTableSteps + 2);
    const double norm = bessel_i0(kKaiserBeta);
    for (std::size_t i = 0; i < table.size(); ++i) {
        const double u = static_cast<double>(i) / kTableSteps;
        const double ratio = std::min(u / kZeroCrossings, 1.0);
        const double window = bessel_i0(kKaiserBeta * std::sqrt(1.0 - ratio * ratio)) / norm;
        const double sinc = u == 0.0 ? 1.0 : std::sin(std::numbers::pi * u) / (std::numbers::pi * u);
        table[i] = sinc * window;
    }
    return table;
}

double filter_at(const std::vector<double>& table, double u) {
    const double position = u * kTableSteps;
    const auto index = static_cast<std::size_t>(position);
    if (index + 1 >= table.size()) {
        return 0.0;
    }
    const double fraction = position - static_cast<double>(index);
    return table[index] + (table[index + 1] - table[index]) * fraction;
}

float average(const float* frame, int from, int step, int channels) {
    float sum = 0.0f;
    int count = 0;
    for (int c = from; c < channels; c += step, ++count) {
        sum += frame[c];
    }
    return count > 0 ? sum / static_cast<float>(count) : 0.0f;
}

// The frame at the same time at another rate, rounded to the nearest.
std::int64_t frame_at_rate(std::int64_t frame, int from_rate, int to_rate) {
    return (frame * to_rate + from_rate / 2) / from_rate;
}

}  // namespace

std::optional<PcmLoop> loop_within(std::optional<PcmLoop> loop, std::size_t frames) {
    if (!loop) {
        return std::nullopt;
    }
    const auto length = static_cast<std::int64_t>(frames);
    loop->start = std::clamp<std::int64_t>(loop->start, 0, length);
    loop->end = std::clamp<std::int64_t>(loop->end, 0, length);
    if (loop->end <= loop->start) {
        return std::nullopt;
    }
    return loop;
}

std::vector<PcmMarker> markers_within(std::vector<PcmMarker> markers, std::size_t frames) {
    const auto length = static_cast<std::int64_t>(frames);
    std::erase_if(markers, [length](const PcmMarker& marker) { return marker.frame < 0 || marker.frame > length; });
    return markers;
}

Pcm with_channels(const Pcm& pcm, int channels) {
    if (channels <= 0) {
        throw std::invalid_argument("a sound needs at least one channel");
    }
    if (pcm.channels == channels) {
        return pcm;
    }
    if (pcm.ambisonic && !full_ambisonic_order(channels)) {
        throw std::invalid_argument("Ambisonic channel conversion needs a complete destination order");
    }
    Pcm out{channels, pcm.sample_rate, {}, pcm.loop, pcm.markers};
    out.ambisonic = pcm.ambisonic;
    out.samples.reserve(pcm.frames() * static_cast<std::size_t>(channels));
    std::vector<double> left_weights;
    std::vector<double> right_weights;
    double left_sum = 0.0;
    double right_sum = 0.0;
    if (channels == 2 && pcm.channels > 2) {
        static constexpr std::array<std::uint32_t, 9> kMasks{0, 0x4, 0x3, 0x7, 0x33, 0x37, 0x3F, 0x13F, 0x63F};
        constexpr std::uint32_t kLeftBits = 0x1u | 0x10u | 0x40u | 0x200u | 0x1000u | 0x8000u;
        constexpr std::uint32_t kRightBits = 0x2u | 0x20u | 0x80u | 0x400u | 0x4000u | 0x20000u;
        const std::uint32_t mask =
            pcm.channel_mask && std::popcount(*pcm.channel_mask) == pcm.channels
                ? *pcm.channel_mask
                : (pcm.channels >= 0 && pcm.channels < static_cast<int>(kMasks.size()) ? kMasks[pcm.channels] : 0u);
        left_weights.resize(static_cast<std::size_t>(pcm.channels));
        right_weights.resize(static_cast<std::size_t>(pcm.channels));
        std::uint32_t remaining = mask;
        for (int c = 0; c < pcm.channels; ++c) {
            double wl = 0.0;
            double wr = 0.0;
            if (mask != 0) {
                const std::uint32_t bit = remaining & (~remaining + 1u);
                remaining ^= bit;
                if ((bit & kLeftBits) != 0) {
                    wl = 1.0;
                } else if ((bit & kRightBits) != 0) {
                    wr = 1.0;
                } else {
                    wl = 0.5;
                    wr = 0.5;
                }
            } else {
                wl = (c % 2 == 0) ? 1.0 : 0.0;
                wr = (c % 2 == 1) ? 1.0 : 0.0;
            }
            left_weights[c] = wl;
            right_weights[c] = wr;
            left_sum += wl;
            right_sum += wr;
        }
    }
    for (std::size_t f = 0; f < pcm.frames(); ++f) {
        const float* frame = pcm.samples.data() + f * static_cast<std::size_t>(pcm.channels);
        if (channels == 1 && !pcm.ambisonic) {
            out.samples.push_back(average(frame, 0, 1, pcm.channels));
        } else if (channels == 2 && pcm.channels == 1) {
            out.samples.insert(out.samples.end(), 2, frame[0]);
        } else if (channels == 2) {
            double left = 0.0;
            double right = 0.0;
            for (int c = 0; c < pcm.channels; ++c) {
                left += left_weights[c] * frame[c];
                right += right_weights[c] * frame[c];
            }
            out.samples.push_back(left_sum > 0.0 ? static_cast<float>(left / left_sum) : 0.0f);
            out.samples.push_back(right_sum > 0.0 ? static_cast<float>(right / right_sum) : 0.0f);
        } else {
            for (int c = 0; c < channels; ++c) {
                out.samples.push_back(c < pcm.channels ? frame[c] : 0.0f);
            }
        }
    }
    return out;
}

Pcm resampled(const Pcm& pcm, int sample_rate) {
    if (sample_rate <= 0 || pcm.sample_rate <= 0) {
        throw std::invalid_argument("a sample rate must be positive");
    }
    if (pcm.sample_rate == sample_rate || pcm.frames() == 0) {
        Pcm same = pcm;
        same.sample_rate = sample_rate;
        return same;
    }
    const auto table = filter_table();
    const double step = static_cast<double>(pcm.sample_rate) / sample_rate;  // input samples per output one
    const double cutoff = std::min(1.0, 1.0 / step) * kPassband;
    const double reach = kZeroCrossings / cutoff;  // in input samples
    const auto in_frames = static_cast<std::int64_t>(pcm.frames());
    const auto out_frames = (in_frames * sample_rate + pcm.sample_rate / 2) / pcm.sample_rate;
    const auto channels = static_cast<std::size_t>(pcm.channels);

    Pcm out{pcm.channels, sample_rate, std::vector<float>(static_cast<std::size_t>(out_frames) * channels)};
    out.channel_mask = pcm.channel_mask;
    out.ambisonic = pcm.ambisonic;
    if (pcm.loop) {
        const PcmLoop loop{frame_at_rate(pcm.loop->start, pcm.sample_rate, sample_rate),
                           frame_at_rate(pcm.loop->end, pcm.sample_rate, sample_rate)};
        out.loop = loop_within(loop, static_cast<std::size_t>(out_frames));
    }
    out.markers = pcm.markers;
    for (auto& marker : out.markers) {
        marker.frame = frame_at_rate(marker.frame, pcm.sample_rate, sample_rate);
    }
    out.markers = markers_within(std::move(out.markers), static_cast<std::size_t>(out_frames));
    std::vector<double> sums(channels);
    for (std::int64_t n = 0; n < out_frames; ++n) {
        const double center = static_cast<double>(n) * step;
        const auto first = std::max<std::int64_t>(0, static_cast<std::int64_t>(std::ceil(center - reach)));
        const auto last = std::min<std::int64_t>(in_frames - 1, static_cast<std::int64_t>(std::floor(center + reach)));
        std::ranges::fill(sums, 0.0);
        double weights = 0.0;
        for (std::int64_t k = first; k <= last; ++k) {
            const double weight = filter_at(table, std::abs(center - static_cast<double>(k)) * cutoff);
            weights += weight;
            const float* frame = pcm.samples.data() + static_cast<std::size_t>(k) * channels;
            for (std::size_t c = 0; c < channels; ++c) {
                sums[c] += weight * frame[c];
            }
        }
        // Dividing by the weights keeps the level exact, at the edges too.
        float* target = out.samples.data() + static_cast<std::size_t>(n) * channels;
        for (std::size_t c = 0; c < channels; ++c) {
            target[c] = weights != 0.0 ? static_cast<float>(sums[c] / weights) : 0.0f;
        }
    }
    return out;
}

Pcm with_format(const Pcm& pcm, int channels, int sample_rate) {
    if (channels < pcm.channels) {
        return resampled(with_channels(pcm, channels), sample_rate);
    }
    return with_channels(resampled(pcm, sample_rate), channels);
}

std::vector<std::int32_t> integer_samples(const Pcm& pcm, int bits) {
    if (bits < 8 || bits > 24) {
        throw std::invalid_argument("integer samples are 8 to 24 bits");
    }
    const double top = static_cast<double>((1 << (bits - 1)) - 1);
    const double bottom = -top - 1.0;
    std::vector<std::int32_t> out;
    out.reserve(pcm.samples.size());
    for (const float sample : pcm.samples) {
        if (std::isnan(sample)) {
            out.push_back(0);
            continue;
        }
        if (!std::isfinite(sample)) {
            out.push_back(static_cast<std::int32_t>(sample > 0 ? top : bottom));
            continue;
        }
        const double value = std::floor(static_cast<double>(sample) * top + 0.5);
        out.push_back(static_cast<std::int32_t>(std::clamp(value, bottom, top)));
    }
    return out;
}

}  // namespace wq::audio
