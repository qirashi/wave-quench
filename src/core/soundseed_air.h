#pragma once

#include "core/rtpc.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace wq {

inline constexpr std::int64_t kSoundSeedWind = 0x00770002;
inline constexpr std::int64_t kSoundSeedWoosh = 0x00780002;

inline constexpr std::size_t kSoundSeedWindPrefixSize = 89;
inline constexpr std::size_t kSoundSeedWooshPrefixSize = 75;
inline constexpr std::size_t kSoundSeedAirMaxDeflectors = 1024;
inline constexpr std::size_t kSoundSeedAirMaxPoints = 4096;

struct SoundSeedAirPoint {
    float x = 0;
    float y = 0;
    std::uint32_t shape = 4;

    friend bool operator==(const SoundSeedAirPoint&, const SoundSeedAirPoint&) = default;
};

struct SoundSeedAirCurve {
    std::uint32_t id = 0;
    std::string_view project_name;
    std::vector<SoundSeedAirPoint> points;

    Curve authored() const;
};

struct SoundSeedWindDeflector {
    float distance = 0;
    float angle_deg = 0;
    float frequency = 440;
    float q_factor = 10;
    float gain = 0;

    std::pair<double, double> pan(float max_distance) const noexcept;
};

struct SoundSeedWindData {
    float max_distance = 10;
    std::vector<SoundSeedWindDeflector> deflectors;
    std::vector<SoundSeedAirCurve> curves;
};

struct SoundSeedWooshDeflector {
    float frequency = 440;
    float q_factor = 10;
    float gain = 0;
};

struct SoundSeedWooshPathPoint {
    float distance = 0;
    float x = 0;
    float y = 0;
};

struct SoundSeedWooshData {
    std::int16_t anchor_index = -1;
    std::vector<SoundSeedWooshDeflector> deflectors;
    std::vector<SoundSeedAirCurve> curves;
    float total_distance = 0;
    std::vector<SoundSeedWooshPathPoint> path;
};

std::optional<SoundSeedWindData> parse_soundseed_wind(std::span<const std::uint8_t> block, bool big_endian = false);
std::optional<SoundSeedWooshData> parse_soundseed_woosh(std::span<const std::uint8_t> block, bool big_endian = false);

}  // namespace wq
