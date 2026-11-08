#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

// Bits as Vorbis packs them: from the lowest bit of each byte up, values
// lowest bit first.

namespace wwtools::audio {

class BitReader {
public:
    explicit BitReader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}

    // Up to 32 bits. Throws std::runtime_error past the end.
    std::uint32_t get(int count) {
        std::uint32_t value = 0;
        for (int i = 0; i < count; ++i, ++position_) {
            if (position_ >= bytes_.size() * 8) {
                throw std::runtime_error("Vorbis data ends too early");
            }
            const auto bit = (bytes_[position_ / 8] >> (position_ % 8)) & 1u;
            value |= static_cast<std::uint32_t>(bit) << i;
        }
        return value;
    }
    bool flag() { return get(1) != 0; }

    std::size_t position() const noexcept { return position_; }
    std::size_t size() const noexcept { return bytes_.size() * 8; }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t position_ = 0;
};

class BitWriter {
public:
    void put(int count, std::uint32_t value) {
        for (int i = 0; i < count; ++i, ++position_) {
            if (position_ % 8 == 0) {
                bytes_.push_back(0);
            }
            bytes_.back() |= static_cast<std::uint8_t>(((value >> i) & 1u) << (position_ % 8));
        }
    }

    // The bytes so far; the last one is filled up with zero bits.
    const std::vector<std::uint8_t>& bytes() const noexcept { return bytes_; }
    std::vector<std::uint8_t> take() noexcept { return std::move(bytes_); }

private:
    std::vector<std::uint8_t> bytes_;
    std::size_t position_ = 0;
};

// Bits needed for `value`: ilog() of the Vorbis spec.
constexpr int bit_length(std::uint32_t value) noexcept {
    int bits = 0;
    for (; value != 0; value >>= 1) {
        ++bits;
    }
    return bits;
}

}  // namespace wwtools::audio
