#pragma once

#include <array>
#include <cstdint>
#include <span>

// MD5 (RFC 1321), for the signature of the audio a FLAC file keeps.

namespace wwtools::audio {

class Md5 {
public:
    void add(std::span<const std::uint8_t> bytes);
    std::array<std::uint8_t, 16> finish();

private:
    void block(const std::uint8_t* data);

    std::array<std::uint32_t, 4> state_{0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    std::array<std::uint8_t, 64> buffer_{};
    std::size_t buffered_ = 0;
    std::uint64_t length_ = 0;  // bytes
};

}  // namespace wwtools::audio
