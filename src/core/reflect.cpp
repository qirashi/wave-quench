#include "core/reflect.h"

#include <wwiser/errors.h>
#include <wwiser/reader.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace wq {
namespace {

using i18n::Text;

constexpr std::size_t kPrefix = 56;
constexpr std::size_t kCurveHeaderSize = 6;
constexpr std::size_t kPointSize = 12;

// Indexed by the plugin's IDs, which differ from the authoring order.
constexpr std::array kCurves{
    ReflectCurveSpec{4, "Distance Attenuation (Image Source vs. Listener)", Text::PropsReflectImageAttenuation,
                     CurveScaling::DB},
    ReflectCurveSpec{3, "Distance Attenuation (Emitter vs. Listener)", Text::PropsReflectEmitterAttenuation,
                     CurveScaling::DB},
    ReflectCurveSpec{7, "Distance Spread (Image Source vs. Listener)", Text::PropsReflectDistanceSpread,
                     CurveScaling::None},
    ReflectCurveSpec{6, "Distance Low-pass Filter (Image Source vs. Listener)", Text::PropsReflectDistanceLpf,
                     CurveScaling::Log},
    ReflectCurveSpec{5, "Distance High-pass Filter (Image Source vs. Listener)", Text::PropsReflectDistanceHpf,
                     CurveScaling::Log},
    ReflectCurveSpec{0, "Diffraction Attenuation", Text::PropsReflectDiffractionAttenuation, CurveScaling::DB},
    ReflectCurveSpec{2, "Diffraction LPF", Text::PropsReflectDiffractionLpf, CurveScaling::Log},
    ReflectCurveSpec{1, "Diffraction HPF", Text::PropsReflectDiffractionHpf, CurveScaling::Log},
};

// Prefer a simple authored value when it encodes to the exact float that the
// bank stores. Inverting the dB/log conversion alone may print -2.9999995
// for an authored -3 dB, whose re-encoding differs by one float ULP.
double reflect_project_y(float stored, CurveScaling scaling) {
    double y = stored;
    if (scaling == CurveScaling::DB) {
        y = stored == -1  ? -200
            : stored == 1 ? 200
            : stored < 0  ? 20 * std::log10(1 + stored)
                          : -20 * std::log10(1 - stored);
    } else if (scaling == CurveScaling::Log) {
        y = std::pow(10, stored);
    }
    if (!std::isfinite(y)) {
        return y;
    }
    const auto encodes = [scaling, stored](double candidate) {
        double result = candidate;
        if (scaling == CurveScaling::DB) {
            result = candidate >= 0 ? 1 - std::pow(10, -candidate / 20) : std::pow(10, candidate / 20) - 1;
        } else if (scaling == CurveScaling::Log) {
            result = std::log10(candidate);
        }
        return static_cast<float>(result) == stored;
    };
    double factor = 1;
    for (int decimals = 0; decimals <= 7; ++decimals, factor *= 10) {
        const double rounded = std::round(y * factor) / factor;
        if (std::abs(rounded - y) <= std::max(1e-5, std::abs(y) * 1e-6) && encodes(rounded)) {
            return rounded;
        }
    }
    return y;
}

bool valid_point(const ReflectPoint& point, CurveScaling scaling) {
    return std::isfinite(point.x) && std::isfinite(point.stored_y) &&
           point.shape <= static_cast<std::uint32_t>(CurveShape::Constant) &&
           std::isfinite(reflect_project_y(point.stored_y, scaling));
}

void append_word(std::vector<std::uint8_t>& bytes, std::uint32_t word, std::size_t width) {
    for (std::size_t i = 0; i < width; ++i) {
        bytes.push_back(static_cast<std::uint8_t>(word >> (8 * i)));
    }
}

}  // namespace

Curve ReflectCurve::authored() const {
    Curve curve;
    curve.scaling = spec->scaling;
    curve.bank_version = 135;
    curve.points.reserve(points.size());
    for (const auto& point : points) {
        curve.points.push_back(
            {point.x, reflect_project_y(point.stored_y, curve.scaling), static_cast<CurveShape>(point.shape)});
    }
    return curve;
}

std::optional<std::vector<ReflectCurve>> reflect_curves(std::span<const std::uint8_t> block) {
    if (block.size() < kPrefix + 2) {
        return std::nullopt;
    }
    wwiser::Reader reader({block.begin(), block.end()});
    reader.seek(kPrefix);
    if (reader.u16() != kCurves.size()) {
        return std::nullopt;
    }
    std::vector<ReflectCurve> curves;
    std::array<bool, kCurves.size()> found{};
    for (std::size_t i = 0; i < kCurves.size(); ++i) {
        const auto offset = reader.position();
        if (block.size() - offset < kCurveHeaderSize) {
            return std::nullopt;
        }
        const auto id = reader.u16();
        const auto reserved = reader.u16();
        const auto count = reader.u16();
        if (id >= kCurves.size() || reserved != 0 || found[id] || count < 2 || count > kReflectMaxPoints ||
            count > (block.size() - reader.position()) / kPointSize) {
            return std::nullopt;
        }
        found[id] = true;
        ReflectCurve curve{id, &kCurves[id], {}, offset};
        curve.points.reserve(count);
        for (std::size_t point_index = 0; point_index < count; ++point_index) {
            const ReflectPoint point{reader.f32(), reader.f32(), reader.u32()};
            if (!valid_point(point, curve.spec->scaling)) {
                return std::nullopt;
            }
            curve.points.push_back(point);
        }
        curves.push_back(std::move(curve));
    }
    return reader.position() == block.size() ? std::optional(std::move(curves)) : std::nullopt;
}

std::vector<std::uint8_t> replace_reflect_curve(std::span<const std::uint8_t> block, std::uint16_t id,
                                                std::span<const ReflectPoint> points) {
    const auto curves = reflect_curves(block);
    if (!curves || id >= kCurves.size()) {
        throw wwiser::Error("invalid Reflect v135 curve table");
    }
    if (points.size() < 2 || points.size() > kReflectMaxPoints ||
        !std::ranges::all_of(points,
                             [id](const ReflectPoint& point) { return valid_point(point, kCurves[id].scaling); }) ||
        !std::ranges::is_sorted(points, {}, &ReflectPoint::x)) {
        throw wwiser::Error("invalid Reflect v135 curve points");
    }
    const auto& original = *std::ranges::find(*curves, id, &ReflectCurve::id);
    const auto prefix = block.first(original.offset + 4);
    const auto tail = block.subspan(original.offset + kCurveHeaderSize + original.points.size() * kPointSize);
    std::vector<std::uint8_t> result;
    result.reserve(prefix.size() + 2 + points.size() * kPointSize + tail.size());
    result.insert(result.end(), prefix.begin(), prefix.end());
    append_word(result, static_cast<std::uint32_t>(points.size()), 2);
    for (const auto& point : points) {
        append_word(result, std::bit_cast<std::uint32_t>(point.x), 4);
        append_word(result, std::bit_cast<std::uint32_t>(point.stored_y), 4);
        append_word(result, point.shape, 4);
    }
    result.insert(result.end(), tail.begin(), tail.end());
    return result;
}

}  // namespace wq
