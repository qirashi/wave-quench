#include "audio/md5.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace wwtools::audio {
namespace {

// Rotation per round and step.
constexpr std::array<int, 16> kShifts{7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};

// floor(2^32 * |sin(i + 1)|).
const std::array<std::uint32_t, 64>& sine_table() {
    static const auto table = [] {
        std::array<std::uint32_t, 64> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = static_cast<std::uint32_t>(std::floor(std::fabs(std::sin(static_cast<double>(i + 1))) * 4294967296.0));
        }
        return values;
    }();
    return table;
}

std::uint32_t read_le32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) | static_cast<std::uint32_t>(p[1]) << 8 |
           static_cast<std::uint32_t>(p[2]) << 16 | static_cast<std::uint32_t>(p[3]) << 24;
}

}  // namespace

void Md5::block(const std::uint8_t* data) {
    std::array<std::uint32_t, 16> words{};
    for (std::size_t i = 0; i < words.size(); ++i) {
        words[i] = read_le32(data + i * 4);
    }
    const auto& sines = sine_table();
    auto [a, b, c, d] = state_;
    for (int i = 0; i < 64; ++i) {
        const int round = i / 16;
        std::uint32_t mixed = 0;
        int word = 0;
        switch (round) {
            case 0: mixed = (b & c) | (~b & d); word = i; break;
            case 1: mixed = (d & b) | (~d & c); word = (5 * i + 1) % 16; break;
            case 2: mixed = b ^ c ^ d; word = (3 * i + 5) % 16; break;
            default: mixed = c ^ (b | ~d); word = (7 * i) % 16; break;
        }
        const std::uint32_t sum = a + mixed + sines[static_cast<std::size_t>(i)] + words[static_cast<std::size_t>(word)];
        a = d;
        d = c;
        c = b;
        b += std::rotl(sum, kShifts[static_cast<std::size_t>(round * 4 + i % 4)]);
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
}

void Md5::add(std::span<const std::uint8_t> bytes) {
    length_ += bytes.size();
    std::size_t offset = 0;
    if (buffered_ > 0) {
        const std::size_t take = std::min(bytes.size(), buffer_.size() - buffered_);
        std::copy_n(bytes.begin(), take, buffer_.begin() + static_cast<std::ptrdiff_t>(buffered_));
        buffered_ += take;
        offset = take;
        if (buffered_ < buffer_.size()) {
            return;
        }
        block(buffer_.data());
        buffered_ = 0;
    }
    for (; offset + 64 <= bytes.size(); offset += 64) {
        block(bytes.data() + offset);
    }
    std::copy(bytes.begin() + static_cast<std::ptrdiff_t>(offset), bytes.end(), buffer_.begin());
    buffered_ = bytes.size() - offset;
}

std::array<std::uint8_t, 16> Md5::finish() {
    const std::uint64_t bits = length_ * 8;
    const std::uint8_t one = 0x80;
    add({&one, 1});
    const std::uint8_t zero = 0;
    while (buffered_ != 56) {
        add({&zero, 1});
    }
    std::array<std::uint8_t, 8> tail{};
    for (std::size_t i = 0; i < tail.size(); ++i) {
        tail[i] = static_cast<std::uint8_t>(bits >> (8 * i));
    }
    add(tail);

    std::array<std::uint8_t, 16> digest{};
    for (std::size_t i = 0; i < digest.size(); ++i) {
        digest[i] = static_cast<std::uint8_t>(state_[i / 4] >> (8 * (i % 4)));
    }
    return digest;
}

}  // namespace wwtools::audio
