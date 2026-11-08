#include "project/guid.hpp"

#include <cstddef>

namespace wwtools::project {
namespace {

// FNV-1a 64 with a different start for each half of the GUID.
std::uint64_t fnv1a64(std::string_view text, std::uint64_t basis) noexcept {
    constexpr std::uint64_t prime = 0x100000001B3ULL;
    std::uint64_t hash = basis;
    for (const char c : text) {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= prime;
    }
    return hash;
}

void store(std::array<std::uint8_t, 16>& bytes, std::size_t at, std::uint64_t value) noexcept {
    for (std::size_t i = 0; i < 8; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>(value >> (56 - 8 * i));
    }
}

}  // namespace

Guid Guid::from_key(std::string_view key) noexcept {
    Guid guid;
    store(guid.bytes_, 0, fnv1a64(key, 0xCBF29CE484222325ULL));
    store(guid.bytes_, 8, fnv1a64(key, 0x84222325CBF29CE4ULL));
    // A version 4 / RFC 4122 GUID, as Wwise makes.
    guid.bytes_[6] = static_cast<std::uint8_t>((guid.bytes_[6] & 0x0F) | 0x40);
    guid.bytes_[8] = static_cast<std::uint8_t>((guid.bytes_[8] & 0x3F) | 0x80);
    return guid;
}

Guid Guid::ranked(std::string_view key, std::uint16_t rank) noexcept {
    Guid guid = from_key(key);
    guid.bytes_[6] = static_cast<std::uint8_t>(0x40 | ((rank >> 8) & 0x0F));
    guid.bytes_[7] = static_cast<std::uint8_t>(rank & 0xFF);
    return guid;
}

std::optional<Guid> Guid::parse(std::string_view text) noexcept {
    if (text.size() != 38 || text.front() != '{' || text.back() != '}') {
        return std::nullopt;
    }
    auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    Guid guid;
    std::size_t byte = 0;
    for (std::size_t i = 1; i + 1 < text.size(); ++i) {
        if (text[i] == '-') {
            continue;
        }
        const int high = digit(text[i]);
        const int low = i + 2 < text.size() ? digit(text[i + 1]) : -1;
        if (high < 0 || low < 0 || byte >= guid.bytes_.size()) {
            return std::nullopt;
        }
        guid.bytes_[byte++] = static_cast<std::uint8_t>(high * 16 + low);
        ++i;
    }
    return byte == guid.bytes_.size() ? std::optional(guid) : std::nullopt;
}

std::string Guid::text() const {
    constexpr char digits[] = "0123456789ABCDEF";
    std::string out = "{";
    for (std::size_t i = 0; i < bytes_.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            out += '-';
        }
        out += digits[bytes_[i] >> 4];
        out += digits[bytes_[i] & 0x0F];
    }
    out += '}';
    return out;
}

}  // namespace wwtools::project
