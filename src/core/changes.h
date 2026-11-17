#pragma once

#include "core/block_value.h"
#include "core/loader.h"

#include <wwiser/node.h>
#include <wwiser/references.h>
#include <wwiser/value.h>
#include <wwiser/wem.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Edits made in a session, kept until they are reverted or saved over the
// originals. Each one belongs to one file and remembers what it replaced.

namespace wq {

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

enum class ChangeKind : std::uint8_t { Media, Field, Structure };

// What a structure change did (core/variants.h).
enum class StructureEdit : std::uint8_t {
    VariantAdded,    // `object` added to `container`, playing `media`
    VariantRemoved,  // `object` removed from `container`
    SwitchMoved,     // `object` of the Switch `container` played by `switch_id` instead of `from_switch`
    RuleCopied,      // transition rule `rule` of the music `container` copied to the end
    RuleRemoved,     // transition rule `rule` of `container` removed
    PathAdded,       // the decision tree of `container` plays `object` at `keys`
    PathMoved,       // the leaf at `from_keys` of the tree of `container` moved to `keys`
    PathRemoved,     // the leaf at `keys` of the tree of `container` removed
};

struct Change {
    ChangeKind kind = ChangeKind::Media;
    FileRef file;

    // Media: the copy that was replaced, its old bytes and the new file.
    MediaLocation location;
    std::filesystem::path source;
    std::vector<std::uint8_t> original;
    std::vector<std::uint8_t> replacement;  // the whole new .wem (a bank may keep only its start)

    // Field: the edited value. The field stays valid: a structure change
    // keeps the tree it was in (see below).
    wwiser::Field* field = nullptr;
    wwiser::FieldValue original_value;
    wwiser::FieldValue value;
    std::int64_t media_id = 0;  // changed with that .wem (music lengths) and reverted with it; 0 if by hand
    std::optional<BlockValue> block;  // the value is in the bytes of the field (a gap) there

    // Structure: the bank is parsed again with the edit. The tree before it
    // is kept, with the fields of the earlier changes, and comes back on
    // revert; so the changes of a bank are reverted from the last one.
    StructureEdit structure = StructureEdit::VariantAdded;
    std::shared_ptr<wwiser::Root> bank_before;
    std::int64_t container = 0;
    std::int64_t object = 0;
    std::int64_t media = 0;
    std::optional<std::int64_t> switch_id;     // added, moved: the switch that plays it (moved: 0 none)
    std::int64_t from_switch = 0;              // moved: the switch that played it, 0 none
    std::optional<MediaLocation> added_media;  // added: its .wem in a package (streamed), removed on revert
    std::vector<wwiser::DroppedReference> dropped;     // removed: references of other objects removed with it
    std::size_t rule = 0;                              // music rules: index in the container's rules
    std::vector<std::int64_t> keys;                    // tree paths: a value per argument, 0 any
    std::vector<std::int64_t> from_keys;               // moved paths: where the leaf was
};

// Something to look at before saving a change.
enum class IssueKind : std::uint8_t {
    NotWem,           // the new file has no RIFF header
    CodecChanged,
    ChannelsChanged,
    SampleRateChanged,
    StreamedPartMissing,  // a prefetched start was replaced, but no streamed copy is loaded
    FirstStreamedInBank,  // a streamed sound added to a bank that streamed nothing before
};

struct Issue {
    IssueKind kind = IssueKind::NotWem;
    std::size_t change = 0;  // index in Workspace::changes()
    std::optional<wwiser::WemInfo> before;
    std::optional<wwiser::WemInfo> after;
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

}  // namespace wq
