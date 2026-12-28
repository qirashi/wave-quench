#pragma once

#include "core/block_value.h"
#include "core/field_path.h"
#include "core/loader.h"
#include "core/reflect.h"

#include <wwiser/bank_edit.h>
#include <wwiser/hierarchy.h>
#include <wwiser/node.h>
#include <wwiser/references.h>
#include <wwiser/value.h>
#include <wwiser/wem.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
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

// Bytes kept once for the copies of a change: the undo history keeps
// copies of the changes it puts back.
class SharedBytes {
public:
    SharedBytes() = default;
    SharedBytes(std::vector<std::uint8_t> bytes)  // NOLINT: bytes are a value
        : bytes_(std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes))) {}

    const std::vector<std::uint8_t>& get() const noexcept { return bytes_ ? *bytes_ : none(); }
    operator const std::vector<std::uint8_t>&() const noexcept { return get(); }  // NOLINT
    operator std::span<const std::uint8_t>() const noexcept { return get(); }     // NOLINT
    std::size_t size() const noexcept { return get().size(); }
    bool empty() const noexcept { return get().empty(); }
    const void* identity() const noexcept { return bytes_.get(); }

private:
    static const std::vector<std::uint8_t>& none() noexcept;

    std::shared_ptr<const std::vector<std::uint8_t>> bytes_;
};

// A value of a bank: a field by its path from the root (wwiser::node_path),
// or a part of one. It is found again in the bank parsed again from its
// bytes, as a structure change and its undo do.
struct FieldAddress {
    std::vector<std::uint32_t> path;
    std::optional<std::size_t> part;

    friend bool operator==(const FieldAddress&, const FieldAddress&) = default;
};

FieldAddress address_of(const wwiser::FieldRef& value);
// The value at `address`; empty if the bank has nothing there.
wwiser::FieldRef value_at(const wwiser::Root& bank, const FieldAddress& address);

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
    PropAdded,       // the property `field_name` the bank left out set to `value` in `container`
    PropRemoved,
    RangeAdded,       // the randomizer range `value` to `other_value` of the property `field_name` of `container`
    PointAdded,       // a point (X `value`, stored Y `other_value`) before point `index` of the curve counted at `path`
    PointRemoved,     // point `index` of the curve counted at `path` removed
    TrackChildAdded,  // `object` of the blend `container` played by its track `index`, at full volume
    TrackChildRemoved,   // `object` of the blend `container` no more played by its track `index`
    ChildMoved,          // `object` moved from `from_container` to `container`, played by `switch_id` there
    UnusedMediaRemoved,  // `media` removed from this bank or package at the user's request
    MatrixReverb,        // `field_name` and `value` define the layout change to effect `container`
    ReflectCurve,        // `index` is the plugin's curve ID in effect `container`
};

constexpr bool is_property_edit(StructureEdit edit) {
    return edit == StructureEdit::PropAdded || edit == StructureEdit::PropRemoved ||
           edit == StructureEdit::RangeAdded || edit == StructureEdit::MatrixReverb ||
           edit == StructureEdit::ReflectCurve;
}

struct ObjectReference {
    std::int64_t owner = 0;
    std::int64_t target = 0;
    std::string field;

    auto operator<=>(const ObjectReference&) const = default;
};

struct Change {
    ChangeKind kind = ChangeKind::Media;
    FileRef file;

    // Media: the copy that was replaced, its old bytes and the new file.
    MediaLocation location;
    std::filesystem::path source;
    std::string archive_source;  // entry in the opened .wqmod archive, preserved across re-encoding
    SharedBytes original;
    SharedBytes replacement;  // the whole new .wem (a structure change: the one it added)
    SharedBytes stored;       // what the copy got: the start of it for a prefetched one

    // Field: the edited value, by its place in the bank, and what it was
    // when edited (the bank may be parsed again since).
    FieldAddress field;
    FieldPath path;  // the same field by names: a mod project finds it in another version of the bank
    std::string field_name;
    std::string owner;                     // the HIRC object or chunk it is in, as shown
    std::optional<std::int64_t> owner_id;  // that object's id
    wwiser::FieldValue original_value;
    wwiser::FieldValue value;
    std::int64_t media_id = 0;  // changed with that .wem (music lengths) and reverted with it; 0 if by hand
    std::optional<BlockValue> block;  // the value is in the bytes of the field (a gap) there

    // Structure: the bank is parsed again with the edit. The bank before it
    // is kept as bytes and parsed again on revert; the changes of the bank
    // made before it are in those bytes, so a bank's changes are reverted
    // from the last one. While the change is undone, `bank_after` keeps the
    // bank with it, for redo.
    StructureEdit structure = StructureEdit::VariantAdded;
    std::shared_ptr<wwiser::BankImage> bank_before;
    std::shared_ptr<wwiser::BankImage> bank_after;
    bool streamed_before = false;  // the bank before it streamed a .wem from a package
    std::int64_t container = 0;
    std::vector<ReflectPoint> reflect_points;
    std::int64_t object = 0;
    std::int64_t media = 0;
    std::int64_t like = 0;                                      // added: the sound it is a copy of
    wwiser::MediaStorage storage = wwiser::MediaStorage::Bank;  // added: where its .wem is
    std::optional<std::int64_t> switch_id;     // added, moved: the switch that plays it (moved: 0 none)
    std::int64_t from_switch = 0;              // moved: the switch that played it, 0 none
    std::int64_t from_container = 0;           // moved children: the container it was in
    std::optional<MediaLocation> added_media;  // added: its .wem in a package (streamed), removed on revert
    std::uint32_t package_block_size = 0;      // removed: alignment of the package entry restored on undo
    bool drop_references = false;
    std::vector<std::int64_t> removed_objects;
    std::vector<ObjectReference> added_references;
    std::vector<std::int64_t> detached_media;          // media IDs no longer referenced after this edit
    std::vector<std::int64_t> removed_media;           // DIDX MediaHeader IDs removed by a field edit
    std::vector<wwiser::DroppedReference> dropped;     // removed: references of other objects removed with it
    std::size_t rule = 0;                              // music rules: index in the container's rules
    std::size_t index = 0;                             // curve points: the point; blend tracks: the track
    wwiser::FieldValue other_value;                    // ranges: the top (`value` the bottom); points: Y
    std::vector<std::int64_t> keys;                    // tree paths: a value per argument, 0 any
    std::vector<std::int64_t> from_keys;               // moved paths: where the leaf was
};

// Something to look at before saving a change.
enum class IssueKind : std::uint8_t {
    NotWem,  // the new file has no RIFF header
    CodecChanged,
    ChannelsChanged,
    SampleRateChanged,
    StreamedPartMissing,    // a prefetched start was replaced, but no streamed copy is loaded
    FirstStreamedInBank,    // a streamed sound added to a bank that streamed nothing before
    UnknownValue,           // a field set to a value its table doesn't name, while it named the original
    MediaEntryBroken,       // a DIDX entry doesn't hold its .wem whole and aligned inside DATA
    SourceMediaMissing,     // an in-bank source whose .wem no loaded bank or file has
    SourceSizeMismatch,     // a source keeps another size than its .wem has (in a bank or a file)
    SourceCodecMismatch,    // a source names another codec than its .wem has
    StreamedSizeOutside,    // a streamed source keeps a size outside its .wem: below its header or past its end
    PrefetchStartMismatch,  // the start of a prefetched .wem in the bank isn't the start of its streamed file
    RemovedObjectReferenced,
    RemovedMediaReferenced,
    ObjectReferenceUnresolved,
    UnusedMedia,
};

// The game won't read the files right: saving asks first.
bool is_error(IssueKind kind) noexcept;

struct Issue {
    IssueKind kind = IssueKind::NotWem;
    std::size_t change = 0;  // index in Workspace::changes()
    std::optional<wwiser::WemInfo> before;
    std::optional<wwiser::WemInfo> after;
    std::int64_t media = 0;     // the .wem of a field change
    std::int64_t found = 0;     // what the bank says (media_checks.h)
    std::int64_t expected = 0;  // what the .wem says
    std::string owner{};          // the object of the source checked (media_checks.h), as shown
    std::optional<MediaLocation> unused_media;
    std::string field{};
};

// Problems of one media change (none for field changes).
std::vector<Issue> check_change(const Change& change, std::size_t index);

enum class SaveTarget : std::uint8_t {
    ModFolder,  // edited files go to `folder`, the originals stay as they are
    InPlace,    // overwrite the originals, keeping a .bak of each once
};

// How the bank headers are written (the xorpad, Workspace::set_xorpad).
enum class HeaderMode : std::uint8_t {
    Keep,     // each bank with the key it was read with, if any
    Encrypt,  // with the workspace's key: plain banks are encrypted, others re-encrypted
    Plain,    // without a key, for tools that can't read encrypted banks
};

struct SaveOptions {
    SaveTarget target = SaveTarget::ModFolder;
    std::filesystem::path folder;
    bool keep_structure = true;  // the path below the opened folder, like the game's folders
    bool verify = true;          // read every written file again
    // Nothing: Encrypt with a key loaded, else Keep (Workspace::header_mode).
    std::optional<HeaderMode> bank_header;
};

struct SaveReport {
    std::vector<std::filesystem::path> written;
    std::vector<std::string> errors;
};

}  // namespace wq
