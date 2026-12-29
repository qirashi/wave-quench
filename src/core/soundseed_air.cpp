#include "core/soundseed_air.h"

#include <wwiser/reader.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace wq {
namespace {

constexpr std::size_t kWindDeflectorSize = 20;
constexpr std::size_t kWooshDeflectorSize = 12;
constexpr std::size_t kCurveHeaderSize = 6;
constexpr std::size_t kCurvePointSize = 12;
constexpr std::size_t kPathPointSize = 12;

struct CurveName {
    std::uint32_t id;
    std::string_view name;
};

constexpr std::array kWindCurves{
    CurveName{0, "AverageVelocity"}, CurveName{3, "Direction"},       CurveName{6, "Variability"},
    CurveName{9, "Gustiness"},       CurveName{20, "FrequencyScale"}, CurveName{23, "QFactorScale"},
    CurveName{26, "GainOffset"},
};

constexpr std::array kWooshCurves{
    CurveName{0, "Speed"},
    CurveName{20, "FrequencyScale"},
    CurveName{23, "QFactorScale"},
    CurveName{26, "GainOffset"},
};

bool has_bytes(const wwiser::Reader& reader, std::size_t total, std::size_t needed) noexcept {
    return reader.position() <= total && needed <= total - reader.position();
}

bool has_entries(const wwiser::Reader& reader, std::size_t total, std::size_t count, std::size_t entry_size) noexcept {
    return reader.position() <= total && count <= (total - reader.position()) / entry_size;
}

bool valid_curve_point(const SoundSeedAirPoint& point) noexcept {
    return std::isfinite(point.x) && std::isfinite(point.y) &&
           point.shape <= static_cast<std::uint32_t>(CurveShape::Constant);
}

std::optional<std::vector<SoundSeedAirCurve>> read_curves(wwiser::Reader& reader, std::size_t total,
                                                          std::span<const CurveName> specs) {
    if (!has_bytes(reader, total, 2)) {
        return std::nullopt;
    }
    const auto count = reader.u16();
    if (count > specs.size()) {
        return std::nullopt;
    }

    std::vector<SoundSeedAirCurve> curves;
    curves.reserve(count);
    std::vector<bool> seen(specs.size(), false);
    for (std::size_t i = 0; i < count; ++i) {
        if (!has_bytes(reader, total, kCurveHeaderSize)) {
            return std::nullopt;
        }
        const auto id = reader.u32();
        const auto point_count = reader.u16();
        const auto found = std::ranges::find(specs, id, &CurveName::id);
        if (found == specs.end()) {
            return std::nullopt;
        }
        const auto spec_index = static_cast<std::size_t>(found - specs.begin());
        if (seen[spec_index] || point_count < 2 || point_count > kSoundSeedAirMaxPoints ||
            !has_entries(reader, total, point_count, kCurvePointSize)) {
            return std::nullopt;
        }
        seen[spec_index] = true;

        SoundSeedAirCurve curve{id, found->name, {}};
        curve.points.reserve(point_count);
        for (std::size_t p = 0; p < point_count; ++p) {
            const SoundSeedAirPoint point{reader.f32(), reader.f32(), reader.u32()};
            if (!valid_curve_point(point)) {
                return std::nullopt;
            }
            curve.points.push_back(point);
        }
        curves.push_back(std::move(curve));
    }
    return curves;
}

double snap_zero(double value) noexcept {
    return std::abs(value) < 1e-12 ? 0.0 : value;
}

}  // namespace

Curve SoundSeedAirCurve::authored() const {
    Curve curve;
    curve.scaling = CurveScaling::None;
    curve.points.reserve(points.size());
    for (const auto& point : points) {
        curve.points.push_back({point.x, point.y, static_cast<CurveShape>(point.shape)});
    }
    return curve;
}

std::pair<double, double> SoundSeedWindDeflector::pan(float max_distance) const noexcept {
    if (max_distance <= 0.0f || distance == 0.0f) {
        return {0.0, 0.0};
    }
    const double radius = (static_cast<double>(distance) / static_cast<double>(max_distance)) * 100.0;
    const double radians = static_cast<double>(angle_deg) * (std::numbers::pi / 180.0);
    const double pan_x = std::clamp(radius * std::sin(radians), -100.0, 100.0);
    const double pan_y = std::clamp(radius * std::cos(radians), -100.0, 100.0);
    return {snap_zero(pan_x), snap_zero(pan_y)};
}

std::optional<SoundSeedWindData> parse_soundseed_wind(std::span<const std::uint8_t> block, bool big_endian) {
    if (block.size() < kSoundSeedWindPrefixSize + 6) {
        return std::nullopt;
    }
    wwiser::Reader reader({block.begin(), block.end()});
    reader.set_big_endian(big_endian);
    reader.seek(kSoundSeedWindPrefixSize);

    const auto deflector_count = reader.u16();
    const auto max_distance = reader.f32();
    if (deflector_count > kSoundSeedAirMaxDeflectors || !std::isfinite(max_distance) || max_distance < 0.0f ||
        !has_entries(reader, block.size(), deflector_count, kWindDeflectorSize)) {
        return std::nullopt;
    }

    SoundSeedWindData data;
    data.max_distance = max_distance;
    data.deflectors.reserve(deflector_count);
    for (std::size_t i = 0; i < deflector_count; ++i) {
        const SoundSeedWindDeflector deflector{reader.f32(), reader.f32(), reader.f32(), reader.f32(), reader.f32()};
        if (!std::isfinite(deflector.distance) || !std::isfinite(deflector.angle_deg) ||
            !std::isfinite(deflector.frequency) || !std::isfinite(deflector.q_factor) ||
            !std::isfinite(deflector.gain)) {
            return std::nullopt;
        }
        data.deflectors.push_back(deflector);
    }

    auto curves = read_curves(reader, block.size(), kWindCurves);
    if (!curves || reader.position() != block.size()) {
        return std::nullopt;
    }
    data.curves = std::move(*curves);
    return data;
}

std::optional<SoundSeedWooshData> parse_soundseed_woosh(std::span<const std::uint8_t> block, bool big_endian) {
    if (block.size() < kSoundSeedWooshPrefixSize + 4) {
        return std::nullopt;
    }
    wwiser::Reader reader({block.begin(), block.end()});
    reader.set_big_endian(big_endian);
    reader.seek(kSoundSeedWooshPrefixSize);

    const auto anchor_index = static_cast<std::int16_t>(reader.u16());
    const auto deflector_count = reader.u16();
    if (deflector_count > kSoundSeedAirMaxDeflectors ||
        (anchor_index != -1 && (anchor_index < 0 || static_cast<std::size_t>(anchor_index) >= deflector_count)) ||
        !has_entries(reader, block.size(), deflector_count, kWooshDeflectorSize)) {
        return std::nullopt;
    }

    SoundSeedWooshData data;
    data.anchor_index = anchor_index;
    data.deflectors.reserve(deflector_count);
    for (std::size_t i = 0; i < deflector_count; ++i) {
        const SoundSeedWooshDeflector deflector{reader.f32(), reader.f32(), reader.f32()};
        if (!std::isfinite(deflector.frequency) || !std::isfinite(deflector.q_factor) ||
            !std::isfinite(deflector.gain)) {
            return std::nullopt;
        }
        data.deflectors.push_back(deflector);
    }

    auto curves = read_curves(reader, block.size(), kWooshCurves);
    if (!curves || !has_bytes(reader, block.size(), 2)) {
        return std::nullopt;
    }
    data.curves = std::move(*curves);

    const auto path_count = reader.u16();
    if (path_count > kSoundSeedAirMaxPoints) {
        return std::nullopt;
    }
    if (path_count > 0) {
        if (!has_bytes(reader, block.size(), 4)) {
            return std::nullopt;
        }
        data.total_distance = reader.f32();
        if (!std::isfinite(data.total_distance) || !has_entries(reader, block.size(), path_count, kPathPointSize)) {
            return std::nullopt;
        }
        data.path.reserve(path_count);
        for (std::size_t i = 0; i < path_count; ++i) {
            const SoundSeedWooshPathPoint point{reader.f32(), reader.f32(), reader.f32()};
            if (!std::isfinite(point.distance) || !std::isfinite(point.x) || !std::isfinite(point.y)) {
                return std::nullopt;
            }
            data.path.push_back(point);
        }
    }
    if (reader.position() != block.size()) {
        return std::nullopt;
    }
    return data;
}

}  // namespace wq
