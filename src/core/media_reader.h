#pragma once

#include "core/workspace.h"

#include <wwiser/bank_edit.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>
#include <unordered_map>
#include <vector>

// Thread-safe indexed media reader over an immutable Workspace.
// Builds O(1) lookup tables lazily per bank/package and caches one open file
// stream per StreamCache (typically one per worker thread) to avoid repeated
// O(N) scans and open/close syscalls when reading thousands of .wem entries.

namespace wq {

class MediaReader {
public:
    class StreamCache {
    public:
        std::vector<std::uint8_t> read(const std::filesystem::path& file, std::uint64_t offset, std::size_t size);

    private:
        std::ifstream stream_;
        const std::filesystem::path* current_ = nullptr;
    };

    explicit MediaReader(const Workspace& workspace);

    MediaReader(const MediaReader&) = delete;
    MediaReader& operator=(const MediaReader&) = delete;

    // Reads the raw bytes of a media location. Throws wwiser::Error /
    // wwiser::ReaderError if missing or unreadable.
    std::vector<std::uint8_t> read(const MediaLocation& location, StreamCache& cache) const;

    // Byte offset of the entry within its bank or package file (0 for
    // in-memory, loose, missing, or fallback entries).
    std::uint64_t sort_offset(const MediaLocation& location) const;

private:
    enum class BankMode : std::uint8_t {
        Disk,
        Memory,
        Fallback,
    };

    struct BankIndex {
        std::unordered_map<std::int64_t, wwiser::BankMedia> media;
        BankMode mode = BankMode::Fallback;
        std::filesystem::path disk_file;
        std::uint64_t data_file_offset = 0;
        std::span<const std::uint8_t> memory_payload;
    };

    struct PackageKey {
        std::uint64_t id = 0;
        std::uint32_t language = 0;

        bool operator==(const PackageKey&) const = default;
    };

    struct PackageKeyHash {
        std::size_t operator()(const PackageKey& key) const noexcept;
    };

    struct Slice {
        std::uint64_t offset = 0;
        std::uint64_t size = 0;
    };

    struct PackageIndex {
        bool direct = false;
        std::filesystem::path disk_file;
        std::unordered_map<PackageKey, Slice, PackageKeyHash> entries;
    };

    void init_bank(std::size_t index) const;
    void init_package(std::size_t index) const;

    const Workspace& workspace_;
    mutable std::vector<BankIndex> banks_;
    mutable std::vector<PackageIndex> packages_;
    mutable std::deque<std::once_flag> bank_once_;
    mutable std::deque<std::once_flag> package_once_;
    mutable std::mutex fallback_mutex_;
};

}  // namespace wq
