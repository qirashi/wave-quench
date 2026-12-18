#pragma once
#include <atomic>
#include <filesystem>
#include <string>
#include <string_view>
#include <span>
#include <vector>
#include <cstdint>

namespace wq {
enum class CompareKind { Bank, Package, Event, Object, Media };
enum class CompareChange { Added, Removed, Modified, Unchanged };
struct VersionChange {
    CompareKind kind;
    CompareChange change;
    std::string file, name, id, language;
    std::uint64_t old_size = 0, new_size = 0;
    std::string old_links, new_links;
    std::string old_name{}, new_name{};
    bool indirect = false;
    std::string moved_from{}, moved_to{};
};
struct VersionComparison {
    std::vector<VersionChange> changes;
    std::vector<VersionChange> hierarchy;
};
struct CompareField {
    std::string name, old_value, new_value;
    CompareChange change = CompareChange::Unchanged;
    std::vector<CompareField> children;
};
std::vector<std::uint8_t> comparison_media(const std::filesystem::path& folder, const VersionChange& change);
std::vector<CompareField> compare_fields(const std::filesystem::path& old_folder,
                                        const std::filesystem::path& new_folder, const VersionChange& change);
struct CompareProgress {
    std::atomic_size_t done{0}, total{0};
    std::atomic_bool stop{false};
};
VersionComparison compare_versions(const std::filesystem::path& old_folder,
                                   const std::filesystem::path& new_folder, CompareProgress& progress,
                                   std::span<const std::filesystem::path> bases = {});
}

