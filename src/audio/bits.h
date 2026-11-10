#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

// Bits as Vorbis packs them: from the lowest bit of each byte up, values
// lowest bit first. And numbers as RIFF files store them: lowest byte first.

namespace wq::audio {

// Appends little-endian numbers, tags and bytes to `out`.
class ByteWriter {
public:
    explicit ByteWriter(std::vector<std::uint8_t>& out) : out_(out) {}

    // The lowest `size` bytes of `value`, lowest first.
    void number(std::uint32_t value, int size) {
        for (int i = 0; i < size; ++i) {
            out_.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
        }
    }
    void u8(std::uint32_t value) { number(value, 1); }
    void u16(std::uint32_t value) { number(value, 2); }
    void u24(std::uint32_t value) { number(value, 3); }
    void u32(std::uint32_t value) { number(value, 4); }
    void tag(const char (&text)[5]) { out_.insert(out_.end(), text, text + 4); }
    void raw(std::span<const std::uint8_t> bytes) { out_.insert(out_.end(), bytes.begin(), bytes.end()); }

private:
    std::vector<std::uint8_t>& out_;
};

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

}  // namespace wq::audio
