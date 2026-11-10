#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

// Whole files as bytes. Errors throw std::runtime_error naming the file.

namespace wq {

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& file);
// Creates the folders on the way; replaces the file if it exists.
void write_bytes(const std::filesystem::path& file, std::span<const std::uint8_t> data);

}  // namespace wq
