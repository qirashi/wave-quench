#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// GUIDs of the objects of an exported project. Wwise only needs them to be
// unique; deriving them from a key ("sound:123") makes a second export of
// the same banks produce the same files.

namespace wwtools::project {

class Guid {
public:
    Guid() = default;

    // Same key, same GUID. Keys name the kind of object and its bank ID.
    static Guid from_key(std::string_view key) noexcept;
    // A GUID from a key that sorts by `rank` (below 4096). Wwise writes some
    // lists of a bank in GUID order (RTPCs of an object, children of a blend
    // track): it compares Data3, then Data2, then Data1 as numbers, and the
    // rank goes into Data3.
    static Guid ranked(std::string_view key, std::uint16_t rank) noexcept;
    // "{8CCCD6EE-C488-4F45-AE14-D11F36B9D1C0}"; nullopt if malformed.
    static std::optional<Guid> parse(std::string_view text) noexcept;

    // "{8CCCD6EE-C488-4F45-AE14-D11F36B9D1C0}"
    std::string text() const;

    friend bool operator==(const Guid&, const Guid&) = default;

private:
    std::array<std::uint8_t, 16> bytes_{};
};

}  // namespace wwtools::project
