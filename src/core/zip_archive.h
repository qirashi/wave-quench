#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A zip archive (the mod project): entries are read one at a time, so a big
// archive isn't held in memory. Errors throw std::runtime_error naming the file.

namespace wq {

class ZipWriter {
public:
    // Writes "<file>.part", renamed over the file by finish(): a failed write
    // leaves the old file or none, never a broken one.
    explicit ZipWriter(const std::filesystem::path& file);
    ~ZipWriter();
    ZipWriter(const ZipWriter&) = delete;
    ZipWriter& operator=(const ZipWriter&) = delete;

    // `compress`: deflate; else stored as it is (sounds are compressed already).
    void add(std::string_view name, std::span<const std::uint8_t> bytes, bool compress);
    void finish();

private:
    struct State;
    std::unique_ptr<State> state_;
};

class ZipReader {
public:
    explicit ZipReader(const std::filesystem::path& file);
    ~ZipReader();
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;

    bool contains(std::string_view name) const;
    std::vector<std::uint8_t> read(std::string_view name) const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

}  // namespace wq
