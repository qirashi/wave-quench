#pragma once

#include "core/changes.h"
#include "core/loader.h"

#include <wwiser/hierarchy.h>
#include <wwiser/log.h>
#include <wwiser/names.h>
#include <wwiser/node.h>
#include <wwiser/package.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// Everything opened in a session: banks, packages and loose .wem, the links
// between them, and the edits not yet reverted. Not thread-safe: loading
// (loader.h) runs elsewhere and its result is added here.

namespace wwtools {

struct BankFile {
    InputFile input;
    std::unique_ptr<wwiser::Root> root;
};

struct PackageFile {
    InputFile input;
    std::unique_ptr<wwiser::Package> package;
};

// A new .wem for every copy of `id` (only `language` in packages, if set).
struct MediaReplacement {
    std::int64_t id = 0;
    std::vector<std::uint8_t> data;
    std::filesystem::path source;
    std::optional<std::uint32_t> language;
};

struct MediaFile {
    InputFile input;
    std::int64_t id = 0;
    std::uint64_t size = 0;
    std::optional<std::vector<std::uint8_t>> replacement;
};

// How many HIRC objects have a name.
struct NameCoverage {
    std::size_t named = 0;
    std::size_t total = 0;
};

NameCoverage name_coverage(std::span<const wwiser::Root* const> banks, wwiser::Names& names);

class Workspace {
public:
    explicit Workspace(wwiser::Logger logger = {});

    // Adds loaded files. Files that are already open are skipped and logged.
    void add(LoadBatch batch);
    void clear();
    bool empty() const noexcept;

    // Names for every bank; usually loaded with load_names() for roots().
    void set_names(std::shared_ptr<wwiser::Names> names, NameCoverage coverage = {});
    const wwiser::Names* names() const noexcept { return names_.get(); }
    NameCoverage coverage() const noexcept { return coverage_; }

    const std::vector<BankFile>& banks() const noexcept { return banks_; }
    const std::vector<PackageFile>& packages() const noexcept { return packages_; }
    const std::vector<MediaFile>& media_files() const noexcept { return media_; }
    std::vector<const wwiser::Root*> roots() const;
    std::vector<std::filesystem::path> files() const;

    const InputFile& input(FileRef file) const;
    std::string file_name(FileRef file) const;
    std::optional<std::size_t> bank_index(const wwiser::Root& root) const;

    const wwiser::Hierarchy& hierarchy() const noexcept { return *hierarchy_; }

    // ------------------------------------------------------------ media

    // Every loaded copy of a .wem: in banks (whole or prefetched start), in
    // packages (each language) and loose files.
    std::vector<MediaLocation> locate_media(std::int64_t id) const;
    std::vector<std::uint8_t> media_bytes(const MediaLocation& location) const;
    // A whole copy of the .wem if one is loaded, else a prefetched start.
    std::optional<MediaLocation> preferred_copy(std::int64_t id) const;
    // Sounds and music tracks that play a .wem.
    std::vector<const wwiser::Object*> media_owners(std::int64_t id) const;
    // "ambient.bnk", "music.pck · ru".
    std::string location_name(const MediaLocation& location) const;
    // All .wem of a file (empty for loose files).
    std::vector<MediaLocation> file_media(FileRef file) const;
    std::string language_name(FileRef package, std::uint32_t language) const;

    // ------------------------------------------------------------ editing

    // Replaces every copy of the .wem (only `language` in packages, if set);
    // a prefetched copy gets the start of the new file. Music tracks that
    // play it get its length (music_length.h), reverted with the .wem.
    // Returns the number of copies replaced.
    std::size_t replace_media(std::int64_t id, std::vector<std::uint8_t> data, const std::filesystem::path& source,
                              std::optional<std::uint32_t> language = std::nullopt);
    // The same for many .wem, the links rebuilt once. The number of copies
    // of each.
    std::vector<std::size_t> replace_media(std::vector<MediaReplacement> replacements);
    // Replaces one copy.
    void replace_media_at(const MediaLocation& location, std::vector<std::uint8_t> data,
                          const std::filesystem::path& source);
    // Throws wwiser::Error if the value doesn't fit the field.
    void set_field(wwiser::Field& field, wwiser::FieldValue value);

    const std::vector<Change>& changes() const noexcept { return changes_; }
    void revert(std::size_t change);
    void revert_media(std::int64_t id);
    bool media_changed(std::int64_t id) const;
    bool file_changed(FileRef file) const;
    const Change* field_change(const wwiser::Field& field) const;
    // Files with changes, in the order of the changes.
    std::vector<FileRef> changed_files() const;
    bool unsaved() const noexcept { return unsaved_; }

    std::vector<Issue> check() const;
    // Where save() writes a file.
    std::filesystem::path output_path(FileRef file, const SaveOptions& options) const;
    // Writes the changed files. A changed bank that a package also holds (as
    // the game's packages do: a copy of the loose bank) goes into it too, and
    // the package is written: the game may load either.
    SaveReport save(const SaveOptions& options);

private:
    void reindex();
    void log(wwiser::LogLevel level, std::string_view message) const;
    bool is_open(const std::filesystem::path& file) const;
    void apply_media(const MediaLocation& location, std::span<const std::uint8_t> data);
    void replace_copy(const MediaLocation& location, std::vector<std::uint8_t> data,
                      const std::filesystem::path& source);
    std::size_t replace_copies(MediaReplacement replacement);
    void fit_music_length(std::int64_t id, std::span<const std::uint8_t> wem);
    void record_field(wwiser::Field& field, wwiser::FieldValue value, std::int64_t media_id);
    void revert_change(std::size_t index);
    std::vector<std::uint8_t> stored_part(const MediaLocation& location, std::span<const std::uint8_t> data) const;
    void record_media(const MediaLocation& location, std::vector<std::uint8_t> original,
                      std::span<const std::uint8_t> stored, std::vector<std::uint8_t> replacement,
                      const std::filesystem::path& source);
    void write_file(FileRef file, const std::filesystem::path& out) const;
    std::optional<std::string> verify_file(FileRef file, const std::filesystem::path& out) const;
    void find_packed_banks();
    std::vector<FileRef> update_packed_banks();
    std::vector<FileRef> files_to_save();

    wwiser::Logger logger_;
    std::vector<BankFile> banks_;
    std::vector<PackageFile> packages_;
    std::vector<MediaFile> media_;
    std::shared_ptr<wwiser::Names> names_;
    NameCoverage coverage_;
    std::unique_ptr<wwiser::Hierarchy> hierarchy_;
    std::unordered_multimap<std::int64_t, MediaLocation> media_index_;
    std::unordered_multimap<std::int64_t, const wwiser::Object*> media_owners_;
    std::vector<Change> changes_;
    // A loaded bank that a package holds byte for byte as loaded.
    struct PackedBank {
        std::size_t bank = 0;
        std::size_t package = 0;
        std::uint32_t language = 0;
    };
    std::vector<PackedBank> packed_banks_;
    bool unsaved_ = false;
};

}  // namespace wwtools
