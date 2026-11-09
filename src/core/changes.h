#pragma once

#include "core/loader.h"
#include "core/wem_info.h"

#include <wwiser/node.h>
#include <wwiser/value.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// Edits made in a session, kept until they are reverted or saved over the
// originals. Each one belongs to one file and remembers what it replaced.

namespace wwtools {

// A loaded file: index in Workspace::banks(), packages() or media_files().
struct FileRef {
    FileKind kind = FileKind::Bank;
    std::size_t index = 0;

    friend bool operator==(const FileRef&, const FileRef&) = default;
};

// One copy of a .wem among the loaded files.
struct MediaLocation {
    FileRef file;
    std::int64_t id = 0;
    std::uint32_t language = 0;  // package entries
    std::size_t size = 0;
    bool prefetch = false;  // the bank keeps only the start, the rest is streamed

    friend bool operator==(const MediaLocation&, const MediaLocation&) = default;
};

enum class ChangeKind : std::uint8_t { Media, Field };

struct Change {
    ChangeKind kind = ChangeKind::Media;
    FileRef file;

    // Media: the copy that was replaced, its old bytes and the new file.
    MediaLocation location;
    std::filesystem::path source;
    std::vector<std::uint8_t> original;
    std::vector<std::uint8_t> replacement;  // the whole new .wem (a bank may keep only its start)

    // Field: the edited value. Fields stay valid: the trees aren't rebuilt.
    wwiser::Field* field = nullptr;
    wwiser::FieldValue original_value;
    wwiser::FieldValue value;
    std::int64_t media_id = 0;  // changed with that .wem (music lengths) and reverted with it; 0 if by hand
};

// Something to look at before saving a change.
enum class IssueKind : std::uint8_t {
    NotWem,           // the new file has no RIFF header
    CodecChanged,
    ChannelsChanged,
    SampleRateChanged,
    StreamedPartMissing,  // a prefetched start was replaced, but no streamed copy is loaded
};

struct Issue {
    IssueKind kind = IssueKind::NotWem;
    std::size_t change = 0;  // index in Workspace::changes()
    std::optional<WemInfo> before;
    std::optional<WemInfo> after;
};

// Problems of one media change (none for field changes).
std::vector<Issue> check_change(const Change& change, std::size_t index);

enum class SaveTarget : std::uint8_t {
    ModFolder,  // edited files go to `folder`, the originals stay as they are
    InPlace,    // overwrite the originals, keeping a .bak of each once
};

struct SaveOptions {
    SaveTarget target = SaveTarget::ModFolder;
    std::filesystem::path folder;
    bool keep_structure = true;  // the path below the opened folder, like the game's folders
    bool verify = true;          // read every written file again
};

struct SaveReport {
    std::vector<std::filesystem::path> written;
    std::vector<std::string> errors;
};

}  // namespace wwtools
