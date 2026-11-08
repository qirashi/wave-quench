#include "audio/flac_encoder.hpp"

#include "audio/md5.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <stdexcept>

namespace wwtools::audio {
namespace {

constexpr int kBlockSize = 4096;
constexpr int kMaxFixedOrder = 4;
constexpr int kMaxLpcOrder = 12;  // the subset's limit up to 48 kHz
constexpr int kCoefPrecision = 12;
constexpr int kMaxShift = 15;
constexpr int kMaxPartitionOrder = 8;
constexpr int kMaxRiceParameter = 30;
constexpr int kNarrowRiceLimit = 14;  // above it the parameters take 5 bits

// ---------------------------------------------------------------- bits

std::uint64_t low_bits(int count) {
    return count >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << count) - 1;
}

// Most significant bit first, as FLAC packs everything.
class BitWriter {
public:
    // Up to 32 bits.
    void put(std::uint64_t value, int count) {
        accumulator_ = (accumulator_ << count) | (value & low_bits(count));
        pending_ += count;
        while (pending_ >= 8) {
            pending_ -= 8;
            bytes_.push_back(static_cast<std::uint8_t>(accumulator_ >> pending_));
        }
        accumulator_ &= low_bits(pending_);
    }
    void put_signed(std::int64_t value, int count) { put(static_cast<std::uint64_t>(value), count); }

    // `zeros` zero bits and a one.
    void put_unary(std::uint32_t zeros) {
        for (; zeros >= 32; zeros -= 32) {
            put(0, 32);
        }
        put(1, static_cast<int>(zeros) + 1);
    }

    void align() {
        if (pending_ > 0) {
            put(0, 8 - pending_);
        }
    }

    const std::vector<std::uint8_t>& bytes() const noexcept { return bytes_; }
    std::vector<std::uint8_t> take() noexcept { return std::move(bytes_); }

private:
    std::vector<std::uint8_t> bytes_;
    std::uint64_t accumulator_ = 0;
    int pending_ = 0;
};

// CRC-8 of the frame header: polynomial x^8 + x^2 + x + 1.
std::uint8_t crc8(std::span<const std::uint8_t> bytes) {
    std::uint8_t crc = 0;
    for (const auto byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = static_cast<std::uint8_t>((crc & 0x80) ? (crc << 1) ^ 0x07 : crc << 1);
        }
    }
    return crc;
}

// CRC-16 of the frame: polynomial x^16 + x^15 + x^2 + 1.
std::uint16_t crc16(std::span<const std::uint8_t> bytes) {
    std::uint16_t crc = 0;
    for (const auto byte : bytes) {
        crc ^= static_cast<std::uint16_t>(byte << 8);
        for (int bit = 0; bit < 8; ++bit) {
            crc = static_cast<std::uint16_t>((crc & 0x8000) ? (crc << 1) ^ 0x8005 : crc << 1);
        }
    }
    return crc;
}

// ---------------------------------------------------------------- residual

std::uint32_t zigzag(std::int32_t value) {
    return (static_cast<std::uint32_t>(value) << 1) ^ static_cast<std::uint32_t>(value >> 31);
}

struct RiceCoding {
    int partition_order = 0;
    std::vector<int> parameters;  // per partition
    bool wide = false;            // 5-bit parameters
    std::uint64_t bits = 0;       // estimated, with the method and order fields
};

struct PartitionCost {
    int parameter = 0;
    std::uint64_t bits = 0;
};

// The parameter for `count` values summing to `sum`: near log2 of the mean.
PartitionCost best_parameter(std::uint64_t count, std::uint64_t sum) {
    if (sum == 0 || count == 0) {
        return {0, count};
    }
    const std::uint64_t mean = sum / count;
    const int guess = mean > 0 ? static_cast<int>(std::bit_width(mean)) - 1 : 0;
    PartitionCost best{0, std::numeric_limits<std::uint64_t>::max()};
    for (int k = std::max(0, guess - 1); k <= std::min(kMaxRiceParameter, guess + 1); ++k) {
        const std::uint64_t bits = count * static_cast<std::uint64_t>(k + 1) + (sum >> k);
        if (bits < best.bits) {
            best = {k, bits};
        }
    }
    return best;
}

// The partition order whose parameters cost least. `residual` starts after
// the warm-up samples of a predictor of `order`.
RiceCoding plan_rice(std::span<const std::uint32_t> folded, int order, int block_size) {
    int max_order = 0;
    while (max_order < kMaxPartitionOrder && block_size % (2 << max_order) == 0 &&
           (block_size >> (max_order + 1)) > order) {
        ++max_order;
    }
    const auto partition_size = static_cast<std::size_t>(block_size >> max_order);
    std::vector<std::uint64_t> sums(std::size_t{1} << max_order);
    std::vector<std::uint64_t> counts(sums.size());
    std::size_t position = 0;
    for (std::size_t p = 0; p < sums.size(); ++p) {
        const std::size_t length = p == 0 ? partition_size - static_cast<std::size_t>(order) : partition_size;
        for (std::size_t i = 0; i < length; ++i) {
            sums[p] += folded[position++];
        }
        counts[p] = length;
    }

    RiceCoding best;
    best.bits = std::numeric_limits<std::uint64_t>::max();
    for (int partition_order = max_order;; --partition_order) {
        RiceCoding coding;
        coding.partition_order = partition_order;
        std::uint64_t bits = 0;
        for (std::size_t p = 0; p < sums.size(); ++p) {
            const auto cost = best_parameter(counts[p], sums[p]);
            coding.parameters.push_back(cost.parameter);
            coding.wide = coding.wide || cost.parameter > kNarrowRiceLimit;
            bits += cost.bits;
        }
        coding.bits = 2 + 4 + bits + sums.size() * (coding.wide ? 5u : 4u);
        if (coding.bits < best.bits) {
            best = std::move(coding);
        }
        if (partition_order == 0) {
            break;
        }
        // The next order down: neighbours merged.
        for (std::size_t p = 0; p < sums.size() / 2; ++p) {
            sums[p] = sums[2 * p] + sums[2 * p + 1];
            counts[p] = counts[2 * p] + counts[2 * p + 1];
        }
        sums.resize(sums.size() / 2);
        counts.resize(counts.size() / 2);
    }
    return best;
}

void write_residual(BitWriter& out, std::span<const std::uint32_t> folded, const RiceCoding& coding, int order,
                    int block_size) {
    out.put(coding.wide ? 1 : 0, 2);
    out.put(static_cast<std::uint64_t>(coding.partition_order), 4);
    const auto partition_size = static_cast<std::size_t>(block_size >> coding.partition_order);
    std::size_t position = 0;
    for (std::size_t p = 0; p < coding.parameters.size(); ++p) {
        const int k = coding.parameters[p];
        out.put(static_cast<std::uint64_t>(k), coding.wide ? 5 : 4);
        const std::size_t length = p == 0 ? partition_size - static_cast<std::size_t>(order) : partition_size;
        for (std::size_t i = 0; i < length; ++i) {
            const std::uint32_t value = folded[position++];
            out.put_unary(value >> k);
            out.put(value, k);
        }
    }
}

// ---------------------------------------------------------------- predictors

std::optional<std::int32_t> narrow(std::int64_t value) {
    if (value < std::numeric_limits<std::int32_t>::min() || value > std::numeric_limits<std::int32_t>::max()) {
        return std::nullopt;
    }
    return static_cast<std::int32_t>(value);
}

// Residual of the fixed polynomial predictor, folded to unsigned; none if a
// value doesn't fit in 32 bits.
std::optional<std::vector<std::uint32_t>> fixed_residual(std::span<const std::int32_t> x, int order) {
    std::vector<std::uint32_t> out;
    out.reserve(x.size() - static_cast<std::size_t>(order));
    for (std::size_t i = static_cast<std::size_t>(order); i < x.size(); ++i) {
        const std::int64_t a = x[i];
        std::int64_t value = a;
        switch (order) {
            case 1: value = a - x[i - 1]; break;
            case 2: value = a - 2 * std::int64_t{x[i - 1]} + x[i - 2]; break;
            case 3: value = a - 3 * std::int64_t{x[i - 1]} + 3 * std::int64_t{x[i - 2]} - x[i - 3]; break;
            case 4:
                value = a - 4 * std::int64_t{x[i - 1]} + 6 * std::int64_t{x[i - 2]} - 4 * std::int64_t{x[i - 3]} +
                        x[i - 4];
                break;
            default: break;
        }
        const auto residual = narrow(value);
        if (!residual) {
            return std::nullopt;
        }
        out.push_back(zigzag(*residual));
    }
    return out;
}

struct Quantized {
    std::vector<std::int32_t> coefs;  // the first one multiplies the previous sample
    int shift = 0;
};

std::optional<Quantized> quantize(std::span<const double> coefs) {
    double largest = 0.0;
    for (const double c : coefs) {
        largest = std::max(largest, std::fabs(c));
    }
    if (largest <= 0.0 || !std::isfinite(largest)) {
        return std::nullopt;
    }
    int exponent = 0;
    std::frexp(largest, &exponent);  // largest < 2^exponent
    const int shift = std::min(kMaxShift, kCoefPrecision - 1 - exponent);
    if (shift < 0) {
        return std::nullopt;
    }
    const int top = (1 << (kCoefPrecision - 1)) - 1;
    Quantized out;
    out.shift = shift;
    double error = 0.0;
    for (const double c : coefs) {
        // The rounding error is carried to the next coefficient.
        error += c * static_cast<double>(1 << shift);
        const auto q = static_cast<std::int32_t>(std::clamp<long>(std::lround(error), -top - 1, top));
        error -= q;
        out.coefs.push_back(q);
    }
    return out;
}

std::optional<std::vector<std::uint32_t>> lpc_residual(std::span<const std::int32_t> x, const Quantized& lpc) {
    const auto order = lpc.coefs.size();
    std::vector<std::uint32_t> out;
    out.reserve(x.size() - order);
    for (std::size_t i = order; i < x.size(); ++i) {
        std::int64_t sum = 0;
        for (std::size_t j = 0; j < order; ++j) {
            sum += std::int64_t{lpc.coefs[j]} * x[i - 1 - j];
        }
        const auto residual = narrow(std::int64_t{x[i]} - (sum >> lpc.shift));
        if (!residual) {
            return std::nullopt;
        }
        out.push_back(zigzag(*residual));
    }
    return out;
}

// Autocorrelation of the block under a Tukey window (half of it tapered).
std::vector<double> autocorrelation(std::span<const std::int32_t> x, int max_lag) {
    const auto n = x.size();
    const double taper = 0.25 * static_cast<double>(n - 1);
    std::vector<double> windowed(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double position = std::min(static_cast<double>(i), static_cast<double>(n - 1 - i));
        const double weight =
            position < taper ? 0.5 * (1.0 - std::cos(std::numbers::pi * position / taper)) : 1.0;
        windowed[i] = weight * x[i];
    }
    std::vector<double> r(static_cast<std::size_t>(max_lag) + 1);
    for (std::size_t lag = 0; lag < r.size(); ++lag) {
        double sum = 0.0;
        for (std::size_t i = lag; i < n; ++i) {
            sum += windowed[i] * windowed[i - lag];
        }
        r[lag] = sum;
    }
    return r;
}

// Levinson-Durbin: the predictor coefficients of every order up to the
// last of `r`, as long as the prediction error stays positive.
std::vector<std::vector<double>> lpc_orders(std::span<const double> r) {
    std::vector<std::vector<double>> orders;
    std::vector<double> a;
    double error = r[0];
    for (std::size_t m = 1; m < r.size() && error > 0.0; ++m) {
        double k = r[m];
        for (std::size_t j = 1; j < m; ++j) {
            k -= a[j - 1] * r[m - j];
        }
        k /= error;
        std::vector<double> next(m);
        for (std::size_t j = 1; j < m; ++j) {
            next[j - 1] = a[j - 1] - k * a[m - j - 1];
        }
        next[m - 1] = k;
        a = std::move(next);
        error *= 1.0 - k * k;
        orders.push_back(a);
    }
    return orders;
}

// ---------------------------------------------------------------- subframes

enum class SubframeType : std::uint8_t { Constant, Verbatim, Fixed, Lpc };

struct Subframe {
    SubframeType type = SubframeType::Verbatim;
    int order = 0;
    Quantized lpc;
    std::vector<std::uint32_t> residual;
    RiceCoding rice;
    std::uint64_t bits = 0;
};

void consider(Subframe& best, Subframe candidate) {
    if (candidate.bits < best.bits) {
        best = std::move(candidate);
    }
}

void consider_fixed(Subframe& best, std::span<const std::int32_t> x, int bps) {
    const int block_size = static_cast<int>(x.size());
    for (int order = 0; order <= std::min(kMaxFixedOrder, block_size - 1); ++order) {
        auto residual = fixed_residual(x, order);
        if (!residual) {
            continue;
        }
        Subframe candidate{SubframeType::Fixed, order, {}, std::move(*residual), {}, 0};
        candidate.rice = plan_rice(candidate.residual, order, block_size);
        candidate.bits = 8 + static_cast<std::uint64_t>(order * bps) + candidate.rice.bits;
        consider(best, std::move(candidate));
    }
}

void consider_lpc(Subframe& best, std::span<const std::int32_t> x, int bps) {
    const int block_size = static_cast<int>(x.size());
    const int max_order = std::min(kMaxLpcOrder, block_size - 1);
    if (max_order < 1) {
        return;
    }
    const auto r = autocorrelation(x, max_order);
    if (r[0] <= 0.0) {
        return;
    }
    for (const auto& coefs : lpc_orders(r)) {
        auto quantized = quantize(coefs);
        if (!quantized) {
            continue;
        }
        auto residual = lpc_residual(x, *quantized);
        if (!residual) {
            continue;
        }
        const int order = static_cast<int>(coefs.size());
        Subframe candidate{SubframeType::Lpc, order, std::move(*quantized), std::move(*residual), {}, 0};
        candidate.rice = plan_rice(candidate.residual, order, block_size);
        candidate.bits = 8 + static_cast<std::uint64_t>(order * bps) + 4 + 5 +
                         static_cast<std::uint64_t>(order * kCoefPrecision) + candidate.rice.bits;
        consider(best, std::move(candidate));
    }
}

Subframe best_subframe(std::span<const std::int32_t> x, int bps) {
    if (std::ranges::adjacent_find(x, std::not_equal_to<>{}) == x.end()) {
        return {SubframeType::Constant, 0, {}, {}, {}, 8 + static_cast<std::uint64_t>(bps)};
    }
    Subframe best{SubframeType::Verbatim, 0, {}, {}, {}, 8 + x.size() * static_cast<std::uint64_t>(bps)};
    consider_fixed(best, x, bps);
    consider_lpc(best, x, bps);
    return best;
}

void write_subframe(BitWriter& out, const Subframe& subframe, std::span<const std::int32_t> x, int bps) {
    const int block_size = static_cast<int>(x.size());
    out.put(0, 1);
    switch (subframe.type) {
        case SubframeType::Constant:
            out.put(0b000000, 6);
            out.put(0, 1);
            out.put_signed(x[0], bps);
            return;
        case SubframeType::Verbatim:
            out.put(0b000001, 6);
            out.put(0, 1);
            for (const auto sample : x) {
                out.put_signed(sample, bps);
            }
            return;
        case SubframeType::Fixed: out.put(0b001000 | static_cast<std::uint64_t>(subframe.order), 6); break;
        case SubframeType::Lpc: out.put(0b100000 | static_cast<std::uint64_t>(subframe.order - 1), 6); break;
    }
    out.put(0, 1);
    for (int i = 0; i < subframe.order; ++i) {
        out.put_signed(x[static_cast<std::size_t>(i)], bps);
    }
    if (subframe.type == SubframeType::Lpc) {
        out.put(kCoefPrecision - 1, 4);
        out.put_signed(subframe.lpc.shift, 5);
        for (const auto coef : subframe.lpc.coefs) {
            out.put_signed(coef, kCoefPrecision);
        }
    }
    write_residual(out, subframe.residual, subframe.rice, subframe.order, block_size);
}

// ---------------------------------------------------------------- frames

enum ChannelAssignment : int { kLeftSide = 8, kSideRight = 9, kMidSide = 10 };

struct EncodedChannel {
    std::vector<std::int32_t> samples;
    int bps = 0;
    Subframe subframe;
};

EncodedChannel encode_channel(std::vector<std::int32_t> samples, int bps) {
    auto subframe = best_subframe(samples, bps);
    return {std::move(samples), bps, std::move(subframe)};
}

struct FramePlan {
    int assignment = 0;
    std::vector<EncodedChannel> channels;
};

// Left and right as they are, or one of them (or the mid) with the side.
FramePlan plan_stereo(std::vector<std::int32_t> left, std::vector<std::int32_t> right, int bps) {
    std::vector<std::int32_t> side(left.size());
    std::vector<std::int32_t> mid(left.size());
    for (std::size_t i = 0; i < left.size(); ++i) {
        side[i] = left[i] - right[i];
        mid[i] = static_cast<std::int32_t>((std::int64_t{left[i]} + right[i]) >> 1);
    }
    auto l = encode_channel(std::move(left), bps);
    auto r = encode_channel(std::move(right), bps);
    auto s = encode_channel(std::move(side), bps + 1);
    auto m = encode_channel(std::move(mid), bps);
    const std::array<std::uint64_t, 4> costs{l.subframe.bits + r.subframe.bits, l.subframe.bits + s.subframe.bits,
                                             s.subframe.bits + r.subframe.bits, m.subframe.bits + s.subframe.bits};
    const auto pair = [](int assignment, EncodedChannel& first, EncodedChannel& second) {
        FramePlan plan{assignment, {}};
        plan.channels.push_back(std::move(first));
        plan.channels.push_back(std::move(second));
        return plan;
    };
    switch (std::ranges::min_element(costs) - costs.begin()) {
        case 0: return pair(1, l, r);
        case 1: return pair(kLeftSide, l, s);
        case 2: return pair(kSideRight, s, r);
        default: return pair(kMidSide, m, s);
    }
}

FramePlan plan_frame(std::vector<std::vector<std::int32_t>> channels, int bps) {
    if (channels.size() == 2) {
        return plan_stereo(std::move(channels[0]), std::move(channels[1]), bps);
    }
    FramePlan plan;
    plan.assignment = static_cast<int>(channels.size()) - 1;
    for (auto& samples : channels) {
        plan.channels.push_back(encode_channel(std::move(samples), bps));
    }
    return plan;
}

struct RateCode {
    int code = 0;
    int extra_bits = 0;
    std::uint32_t extra = 0;
};

RateCode rate_code(int rate) {
    constexpr std::array<std::pair<int, int>, 11> kRates{{{88200, 1}, {176400, 2}, {192000, 3}, {8000, 4},
                                                          {16000, 5}, {22050, 6}, {24000, 7}, {32000, 8},
                                                          {44100, 9}, {48000, 10}, {96000, 11}}};
    for (const auto& [value, code] : kRates) {
        if (value == rate) {
            return {code, 0, 0};
        }
    }
    const auto r = static_cast<std::uint32_t>(rate);
    if (r % 1000 == 0 && r / 1000 <= 0xFF) {
        return {12, 8, r / 1000};
    }
    if (r <= 0xFFFF) {
        return {13, 16, r};
    }
    if (r % 10 == 0 && r / 10 <= 0xFFFF) {
        return {14, 16, r / 10};
    }
    return {0, 0, 0};  // from STREAMINFO
}

// The frame number coded like UTF-8 (up to 36 bits).
void put_frame_number(BitWriter& out, std::uint64_t number) {
    if (number < 0x80) {
        out.put(number, 8);
        return;
    }
    // With n continuation bytes the value has 5n + 6 bits (36 for six).
    int extra = 1;
    while (extra < 6 && number >= (std::uint64_t{1} << (5 * extra + 6))) {
        ++extra;
    }
    // n + 1 leading ones, then a zero: 110xxxxx, 1110xxxx ... 11111110.
    const auto marker = static_cast<std::uint64_t>(0xFF00 >> (extra + 1)) & 0xFF;
    out.put(marker | (number >> (6 * extra)), 8);
    for (int i = extra - 1; i >= 0; --i) {
        out.put(0x80 | ((number >> (6 * i)) & 0x3F), 8);
    }
}

int sample_size_code(int bits) {
    return bits == 16 ? 0b100 : 0b110;
}

std::vector<std::uint8_t> encode_frame(std::vector<std::vector<std::int32_t>> channels, int bits, int sample_rate,
                                       std::uint64_t number) {
    const int block_size = static_cast<int>(channels.front().size());
    const auto plan = plan_frame(std::move(channels), bits);
    const auto rate = rate_code(sample_rate);
    const bool full_block = block_size == kBlockSize;

    BitWriter out;
    out.put(0xFFF8, 16);  // sync code, fixed block size
    out.put(full_block ? 0b1100 : 0b0111, 4);
    out.put(static_cast<std::uint64_t>(rate.code), 4);
    out.put(static_cast<std::uint64_t>(plan.assignment), 4);
    out.put(static_cast<std::uint64_t>(sample_size_code(bits)), 3);
    out.put(0, 1);
    put_frame_number(out, number);
    if (!full_block) {
        out.put(static_cast<std::uint64_t>(block_size - 1), 16);
    }
    if (rate.extra_bits > 0) {
        out.put(rate.extra, rate.extra_bits);
    }
    out.put(crc8(out.bytes()), 8);

    for (const auto& channel : plan.channels) {
        write_subframe(out, channel.subframe, channel.samples, channel.bps);
    }
    out.align();
    out.put(crc16(out.bytes()), 16);
    return out.take();
}

// The samples as the MD5 of STREAMINFO takes them: interleaved, little-endian.
void add_to_md5(Md5& md5, std::span<const std::int32_t> interleaved, int bits) {
    const int width = bits / 8;
    std::vector<std::uint8_t> bytes;
    bytes.reserve(interleaved.size() * static_cast<std::size_t>(width));
    for (const auto sample : interleaved) {
        for (int i = 0; i < width; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint32_t>(sample) >> (8 * i)));
        }
    }
    md5.add(bytes);
}

struct StreamInfo {
    int block_size = kBlockSize;
    std::uint32_t min_frame = 0;
    std::uint32_t max_frame = 0;
    int sample_rate = 0;
    int channels = 0;
    int bits = 0;
    std::uint64_t frames = 0;
    std::array<std::uint8_t, 16> md5{};
};

std::vector<std::uint8_t> header(const StreamInfo& info) {
    BitWriter out;
    for (const char c : {'f', 'L', 'a', 'C'}) {
        out.put(static_cast<std::uint8_t>(c), 8);
    }
    out.put(0x80, 8);  // the last metadata block, STREAMINFO
    out.put(34, 24);
    out.put(static_cast<std::uint64_t>(info.block_size), 16);
    out.put(static_cast<std::uint64_t>(info.block_size), 16);
    out.put(info.min_frame, 24);
    out.put(info.max_frame, 24);
    out.put(static_cast<std::uint64_t>(info.sample_rate), 20);
    out.put(static_cast<std::uint64_t>(info.channels - 1), 3);
    out.put(static_cast<std::uint64_t>(info.bits - 1), 5);
    out.put(info.frames >> 32, 4);
    out.put(info.frames & 0xFFFFFFFFu, 32);
    for (const auto byte : info.md5) {
        out.put(byte, 8);
    }
    return out.take();
}

}  // namespace

std::vector<std::uint8_t> flac_file(const Pcm& pcm, int bits) {
    if (bits != 16 && bits != 24) {
        throw std::invalid_argument("FLAC is written with 16 or 24 bits");
    }
    if (pcm.channels < 1 || pcm.channels > 8) {
        throw std::invalid_argument("FLAC holds 1 to 8 channels");
    }
    if (pcm.sample_rate < 1 || pcm.sample_rate >= (1 << 20)) {
        throw std::invalid_argument("FLAC doesn't hold this sample rate");
    }
    const auto samples = integer_samples(pcm, bits);
    const auto channels = static_cast<std::size_t>(pcm.channels);
    const std::uint64_t total = pcm.frames();

    StreamInfo info;
    info.sample_rate = pcm.sample_rate;
    info.channels = pcm.channels;
    info.bits = bits;
    info.frames = total;
    // A stream shorter than a block says so; STREAMINFO allows 16 at least.
    info.block_size = static_cast<int>(std::clamp<std::uint64_t>(total, 16, kBlockSize));
    info.min_frame = std::numeric_limits<std::uint32_t>::max();

    Md5 md5;
    std::vector<std::uint8_t> frames;
    std::uint64_t number = 0;
    for (std::uint64_t start = 0; start < total; start += kBlockSize, ++number) {
        const auto length = static_cast<std::size_t>(std::min<std::uint64_t>(kBlockSize, total - start));
        const std::span<const std::int32_t> block(samples.data() + start * channels, length * channels);
        add_to_md5(md5, block, bits);
        std::vector<std::vector<std::int32_t>> split(channels, std::vector<std::int32_t>(length));
        for (std::size_t i = 0; i < length; ++i) {
            for (std::size_t c = 0; c < channels; ++c) {
                split[c][i] = block[i * channels + c];
            }
        }
        const auto frame = encode_frame(std::move(split), bits, pcm.sample_rate, number);
        info.min_frame = std::min(info.min_frame, static_cast<std::uint32_t>(frame.size()));
        info.max_frame = std::max(info.max_frame, static_cast<std::uint32_t>(frame.size()));
        frames.insert(frames.end(), frame.begin(), frame.end());
    }
    if (total == 0) {
        info.min_frame = 0;
    }
    info.md5 = md5.finish();

    auto file = header(info);
    file.insert(file.end(), frames.begin(), frames.end());
    return file;
}

}  // namespace wwtools::audio
