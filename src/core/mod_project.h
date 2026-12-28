#pragma once

#include "core/field_path.h"
#include "core/workspace.h"

#include <wwiser/hierarchy.h>
#include <wwiser/value.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A mod project (.wqmod): the files of the game a mod is made of and the
// edits made to them, by ids and names, to open again and to apply to
// another version of the game. A zip: project.json, the new .wem and the
// sounds they were made from. The format is in docs/wqmod-format.md.

namespace wq {

class ZipReader;

inline constexpr std::string_view kModProjectExtension = ".wqmod";
inline constexpr std::int64_t kModProjectFormat = 4;

// A file of the game by its path below the game folder ("/" between the
// folders); a bank kept in a package by the package, its id and language.
struct ProjectFile {
    std::string path;
    std::int64_t bank = 0;
    std::uint32_t language = 0;

    friend bool operator==(const ProjectFile&, const ProjectFile&) = default;
};

enum class RecordKind : std::uint8_t {
    Media,  // a copy of a .wem replaced
    Field,  // a value of a bank
    VariantAdded,
    VariantRemoved,
    SwitchMoved,
    RuleCopied,
    RuleRemoved,
    PathAdded,
    PathMoved,
    PathRemoved,
    PropAdded,
    PropRemoved,
    RangeAdded,
    PointAdded,
    PointRemoved,
    TrackChildAdded,
    TrackChildRemoved,
    ChildMoved,
    UnusedMediaRemoved,
    MatrixReverb,
    ReflectCurve,
};

// An edit (Change) by ids and names. The structure edits keep the fields
// of Change (core/changes.h).
struct ChangeRecord {
    RecordKind kind = RecordKind::Media;
    ProjectFile file;

    // Media: the copy of `media` in `file`, of `language` in a package.
    std::int64_t media = 0;
    std::uint32_t language = 0;
    std::string original;     // hash of the copy it replaced (content_hash): the game's differs if it changed
    std::string wem;          // entry of the archive with the new .wem; added sounds too
    std::string source;       // entry with the sound it was made from; empty if it wasn't found
    std::string source_path;  // where that sound was

    // Field: the value at `path`; `block`: at that offset in the field's bytes.
    std::optional<FieldPath> path;
    std::optional<std::size_t> block;
    std::optional<wwiser::FieldValue> original_value;
    std::optional<wwiser::FieldValue> value;

    // Structure edits.
    std::int64_t container = 0;
    std::int64_t object = 0;
    std::int64_t like = 0;
    std::optional<std::int64_t> switch_id;
    std::int64_t from_switch = 0;
    std::int64_t from_container = 0;
    std::size_t rule = 0;
    std::vector<std::int64_t> keys;
    std::vector<std::int64_t> from_keys;
    std::string property;  // added: its name, as property_table.h has it; `value` its value
    std::size_t index = 0;  // curve points: the point, the curve counted at `path`; blend tracks: the track
    std::vector<ReflectPoint> reflect_points;       // Reflect: the points of the plugin's curve ID `index`
    std::optional<wwiser::FieldValue> other_value;  // ranges: the top (`value` the bottom); points: Y (`value` X)
    bool drop_references = false;
    wwiser::MediaStorage storage = wwiser::MediaStorage::Bank;
    std::optional<ProjectFile> package;  // the package a new sound streams from

    friend bool operator==(const ChangeRecord&, const ChangeRecord&) = default;
};

struct ModProject {
    std::int64_t format = kModProjectFormat;
    // Absolute here; the file keeps them relative to it when they are near
    // (project_path_text).
    std::filesystem::path game_folder;
    std::filesystem::path mod_folder;  // the last export, may be empty
    // How the project exports, as SaveOptions.
    bool export_in_place = false;
    bool keep_structure = true;
    bool verify_export = true;
    std::optional<HeaderMode> bank_header;  // nothing: by the key (Workspace::header_mode)
    bool whole_folder = false;         // the game folder was opened as a whole
    std::vector<ProjectFile> files;    // the files that were open
    std::string voice_language;        // the one chosen, if any
    std::vector<std::uint8_t> xorpad;  // the project's shared bank-header key, if any
    bool xorpad_recovered = false;     // the key was recovered from the banks, not read from a file
    std::vector<ChangeRecord> changes;
};

// FNV-1a 64 of the bytes, as 16 hex digits.
std::string content_hash(std::span<const std::uint8_t> bytes);

// A folder in the project file: relative to the project's folder when it is
// near (at most two folders up), else absolute. "/" between the folders.
std::string project_path_text(const std::filesystem::path& folder, const std::filesystem::path& project_file);
std::filesystem::path project_path(std::string_view text, const std::filesystem::path& project_file);

// How the project exports.
SaveOptions export_options(const ModProject& project);

// Where a file of the project is: below the game folder, or its own path.
std::filesystem::path game_file_path(const std::filesystem::path& game_folder, const ProjectFile& file);

// The folder every open file is in: the game folder of a project.
std::filesystem::path common_folder(const Workspace& workspace);

// The open files and the changes as a project. `missing_sources` gets the
// sounds a .wem was made from that are neither on the disk nor in the
// previous project: the .wem is kept without them.
struct PreservedChange {
    std::size_t after_applied = 0;  // number of applied ChangeRecords preceding this skipped record
    ChangeRecord record;
};

struct ProjectSource {
    std::filesystem::path game_folder;
    SaveOptions export_options;  // the folder: the last export, may be empty
    bool whole_folder = false;
    std::string voice_language;
    // The project the files were opened from: the sounds no longer on the
    // disk are taken from it. It may be `file` itself.
    std::filesystem::path previous;
    // Unapplied entries kept from `previous` when the project was partially opened.
    std::filesystem::path preserved_game_folder;
    std::vector<ProjectFile> preserved_files;
    std::vector<PreservedChange> preserved_changes;
};
void save_mod_project(const Workspace& workspace, const ProjectSource& source, const std::filesystem::path& file,
                      std::vector<std::filesystem::path>& missing_sources);

// Throws std::runtime_error if it isn't a project or of a newer format.
ModProject read_mod_project(const ZipReader& archive, const std::filesystem::path& file);

// Where a file of the project is now: an index of the workspace's files.
std::optional<FileRef> find_project_file(const Workspace& workspace, const std::filesystem::path& game_folder,
                                         const ProjectFile& file);

// The files of the project to open: its game folder as a whole and the
// files added from elsewhere, or the files that were open (each with its own
// folder, as collect_inputs gives).
std::vector<InputFile> project_inputs(const ModProject& project);

// The banks kept in packages the project needs, not open yet
// (Workspace::packed_bank_input of each).
std::vector<PackedBankInput> missing_packed_banks(const Workspace& workspace, const ModProject& project);

// ------------------------------------------------------------ applying

enum class ApplyStatus : std::uint8_t {
    Applied,
    Warning,  // applied, but the game's file isn't what it was
    Skipped,  // not applied
};

enum class ApplyReason : std::uint8_t {
    None,
    FileMissing,      // the bank or package isn't open
    ObjectMissing,    // the object or the copy of the .wem isn't there
    FieldMissing,     // the bank has no such value
    LayoutChanged,    // the value would make its object read as other fields
    OriginalChanged,  // the game's value or .wem isn't the one the edit replaced
    Reencoded,        // the .wem was made again from its sound for the new original
    IdChanged,        // a sound added under another id (its id is taken): `detail`
    MediaStillUsed,   // the selected .wem is used in the loaded banks
    Failed,           // the edit threw: `detail`
};

struct ApplyResult {
    std::size_t record = 0;  // index in ModProject::changes
    ApplyStatus status = ApplyStatus::Applied;
    ApplyReason reason = ApplyReason::None;
    std::string detail{};
};

// A .wem made again from its sound for another original (audio::encode_replacement):
// (original, sound, its file name) -> new .wem. Throws if it can't.
using Reencode = std::function<std::vector<std::uint8_t>(std::span<const std::uint8_t>, std::vector<std::uint8_t>,
                                                         const std::filesystem::path&)>;

// Applies the changes in order to the open files; one result per change.
// Without `reencode` a .wem whose original changed is kept as it is.
std::vector<ApplyResult> apply_mod_project(Workspace& workspace, const ModProject& project, const ZipReader& archive,
                                           const Reencode& reencode);

}  // namespace wq
