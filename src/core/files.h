#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

// Whole files as bytes. Errors throw std::runtime_error naming the file.

namespace wq {

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& file);
// A unique temporary path beside `file` ("<file>.<pid>.<n>.part") for atomic writes.
std::filesystem::path unique_part_path(const std::filesystem::path& file);
// Through a unique ".part" file, renamed over the file at the end: a failed write
// leaves the old file or none, never a broken one. Creates the folders on the way.
void write_bytes(const std::filesystem::path& file, std::span<const std::uint8_t> data);
// Like write_bytes, but refuses to overwrite an existing file atomically.
// Returns true if written, false if `file` already existed.
bool write_bytes_exclusive(const std::filesystem::path& file, std::span<const std::uint8_t> data);

}  // namespace wq
