#pragma once

#include <wwiser/names.h>
#include <wwiser/node.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Name bases (.wqn): hashed object names and explicit media ID to WAV mappings.
// The format is in docs/wqn-format.md.

namespace wq {

inline constexpr std::string_view kNameBaseExtension = ".wqn";
inline constexpr int kSupportedNameBaseVersion = 2;

// A tag in several languages: "@name Text" and "@name:en Text".
struct LocalizedText {
    // Language code ("ru", "en"; empty without one) and text, in file order.
    std::vector<std::pair<std::string, std::string>> values;

    void set(std::string_view language, std::string_view text);
    // The text in `language`, else the one without a code, else the first;
    // empty if there's none.
    std::string_view in(std::string_view language) const;
};

struct SyncGroupEntry {
    std::string group;
    std::vector<std::string> values;
};

struct NameBase {
    std::filesystem::path file;
    std::optional<int> version;                  // "@version <n>", if present
    LocalizedText name;                          // "@name", else the file name without the extension
    LocalizedText title;                         // "@title": what the names are, e.g. events; may be empty
    std::vector<std::string> names;              // in file order, without repeats
    std::vector<SyncGroupEntry> state_groups;    // from [States]
    std::vector<SyncGroupEntry> switch_groups;   // from [Switches]
    std::unordered_map<std::uint32_t, std::string> media;  // explicit media IDs and relative WAV paths
    std::size_t size() const noexcept { return names.size() + media.size(); }
    std::vector<std::size_t> rejected_lines;         // invalid entries (1-based)
    std::vector<std::size_t> unknown_tag_lines;      // "@" lines of other tags, skipped
    std::vector<std::size_t> unknown_section_lines;  // "[...]" lines of other sections, read as ungrouped
};

// Normalize a relative WAV path for [Media]. Empty for invalid paths.
std::string media_base_path(std::string_view path);

struct MediaImportResult {
    std::size_t written = 0;
    std::size_t skipped_conflicts = 0;
};

// Merge unambiguous media IDs into a new v2 base. Never replace an existing file.
MediaImportResult import_media_base(std::span<const std::filesystem::path> reports,
                                    const std::filesystem::path& output);

struct NameBaseHeader {
    std::filesystem::path file;
    std::optional<int> version;
    LocalizedText name;
    LocalizedText title;
};

// Reads only leading @version/@name/@title tags without parsing the body.
NameBaseHeader read_name_base_header(const std::filesystem::path& file);

// Reads a base; throws std::runtime_error if the file can't be read.
NameBase read_name_base(const std::filesystem::path& file);

// Reads a base from in-memory UTF-8 text.
NameBase read_name_base_text(std::string_view content, const std::filesystem::path& file = {});

// The *.wqn of a folder, sorted by name; none if there's no folder.
std::vector<std::filesystem::path> find_name_bases(const std::filesystem::path& folder);

// Adds the names of a base to `names`; names already there are kept.
// Returns how many IDs got a name.
std::size_t add_name_base(wwiser::Names& names, const NameBase& base);

// The values of the bank fields that can be hashes of names: what a base can
// name in these banks.
std::unordered_set<std::uint32_t> hashed_ids(std::span<const wwiser::Root* const> banks);

// How many names of the base are among `ids`.
std::size_t count_found(const NameBase& base, const std::unordered_set<std::uint32_t>& ids,
                        const std::unordered_set<std::uint32_t>& media_ids = {});

}  // namespace wq
