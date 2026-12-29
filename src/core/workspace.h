#pragma once

#include "core/changes.h"
#include "core/history.h"
#include "core/loader.h"
#include "core/media_checks.h"
#include "core/variants.h"

#include <wwiser/errors.h>
#include <wwiser/hierarchy.h>
#include <wwiser/log.h>
#include <wwiser/names.h>
#include <wwiser/node.h>
#include <wwiser/package.h>
#include <wwiser/references.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Everything opened in a session: banks, packages and loose .wem, the links
// between them, and the edits not yet reverted. Not thread-safe: loading
// (loader.h) runs elsewhere and its result is added here.

namespace wq {

struct BankFile {
    InputFile input;
    std::shared_ptr<wwiser::Root> root;  // a structure change replaces it and keeps the old one
    // Opened from a package entry (load_packed_banks): no file of its own,
    // saved into the package, closed with it.
    bool in_package = false;
    // The header key of its file after saving it in place, if another than
    // the one it was read with (Reader::xorpad).
    std::optional<std::vector<std::uint8_t>> written_key;
};

struct PackageFile {
    InputFile input;
    std::unique_ptr<wwiser::Package> package;
};

// Which copies of a .wem a replacement takes (Workspace::copies_to_replace).
struct ReplaceScope {
    std::optional<std::uint32_t> package_language;  // only this one in packages (an entry's)
    // The language of the bank the sound is shown in, in place of the voice
    // language; none for SFX banks and lists of several banks.
    std::optional<std::uint32_t> language;
};

// A new .wem for the copies of `id` that `scope` takes, or for `copies`.
struct MediaReplacement {
    std::int64_t id = 0;
    std::vector<std::uint8_t> data;
    std::filesystem::path source;
    ReplaceScope scope;
    std::optional<std::vector<MediaLocation>> copies{};  // these instead of the scope's (a mod project)
    std::string archive_source{};                        // sources/... entry from an opened .wqmod archive
};

struct MediaFile {
    InputFile input;
    std::int64_t id = 0;
    std::uint64_t size = 0;
    std::optional<std::vector<std::uint8_t>> replacement;
};

// A language of voices: the banks of a language, the copies of a .wem in a
// package's language, loose .wem in the folder of a language. SFX has id 0.
struct VoiceLanguage {
    std::uint32_t id = 0;
    std::string name;
    bool verified = false;  // name confirmed by the ID, rather than a path label
};

// How many HIRC objects and unique events have a name.
struct NameCoverage {
    std::size_t named = 0;
    std::size_t total = 0;
    std::size_t events_named = 0;
    std::size_t events_total = 0;
};

NameCoverage name_coverage(std::span<const wwiser::Root* const> banks, wwiser::Names& names);

// A field edit refused: the value decides what is read after it (a count, a
// flag, a type), and its object would read as other fields.
class LayoutChangedError final : public wwiser::Error {
public:
    using wwiser::Error::Error;
};

// A DIDX entry edit refused: the entry would point outside DATA.
class MediaOutsideDataError final : public wwiser::Error {
public:
    using wwiser::Error::Error;
};

class Workspace {
public:
    explicit Workspace(wwiser::Logger logger = {});

    // Adds loaded files. Files that are already open are skipped and logged.
    // Returns the indices of the banks added with files of their own.
    std::vector<std::size_t> add(LoadBatch batch);
    void clear();
    // Some of the files; the others keep their changes. The saved changes
    // of the closed files go with them; unsaved ones keep a file open: a
    // change of its own, or a new sound of another bank streamed from it.
    bool can_close(std::span<const FileRef> files) const;
    // Throws wwiser::Error if !can_close(files). The banks opened from a
    // closed package go with it.
    void close(std::span<const FileRef> files);
    bool empty() const noexcept;

    const wwiser::ParseOptions& bank_options() const noexcept { return bank_options_; }
    // The shared bank-header key; `recovered`: guessed from the banks
    // (recover_xorpad), not read from a file.
    void set_xorpad(std::optional<std::vector<std::uint8_t>> key, bool recovered = false) {
        bank_options_.xorpad = std::move(key);
        xorpad_recovered_ = recovered && has_xorpad();
    }
    bool has_xorpad() const noexcept { return bank_options_.xorpad && !bank_options_.xorpad->empty(); }
    bool xorpad_recovered() const noexcept { return xorpad_recovered_; }
    bool has_encrypted_bank() const noexcept;

    // Names for every bank; usually loaded with load_names() for roots().
    void set_names(std::shared_ptr<wwiser::Names> names, NameCoverage coverage = {});
    const wwiser::Names* names() const noexcept { return names_.get(); }
    NameCoverage coverage() const noexcept { return coverage_; }

    const std::vector<BankFile>& banks() const noexcept { return banks_; }
    const std::vector<PackageFile>& packages() const noexcept { return packages_; }
    const std::vector<MediaFile>& media_files() const noexcept { return media_; }
    std::vector<const wwiser::Root*> roots() const;
    std::vector<std::filesystem::path> files() const;
    // file_key of each of files().
    std::unordered_set<std::string> open_files() const;

    const InputFile& input(FileRef file) const;
    std::string file_name(FileRef file) const;
    std::optional<std::size_t> bank_index(const wwiser::Root& root) const;

    const wwiser::Hierarchy& hierarchy() const noexcept { return *hierarchy_; }

    std::unordered_set<std::uint32_t> media_ids() const;

    // ------------------------------------------------------------ media

    // Every loaded copy of a .wem: in banks (whole or prefetched start), in
    // packages (each language) and loose files.
    std::vector<MediaLocation> locate_media(std::int64_t id) const;
    std::vector<std::uint8_t> media_bytes(const MediaLocation& location) const;
    // A whole copy of the .wem if one is loaded, else a prefetched start;
    // of each, one in_voice_language first.
    std::optional<MediaLocation> preferred_copy(std::int64_t id) const;
    // Objects (sounds, music tracks, FX/AudioDevices) that reference a .wem.
    std::vector<const wwiser::Object*> media_owners(std::int64_t id) const;
    // Whether any open bank or unopened packed/loose bank compatible with this copy's language references `id`.
    bool media_in_use(FileRef file, std::int64_t id, std::uint32_t language = 0) const;
    // "ambient.bnk", "voiceover_crew.bnk · ru", "music.pck · ru".
    std::string location_name(const MediaLocation& location) const;
    // All .wem of a file (empty for loose files).
    std::vector<MediaLocation> file_media(FileRef file) const;
    std::string language_name(FileRef package, std::uint32_t language) const;

    // ------------------------------------------------------------ voice languages

    // The languages of the open files, by name.
    std::vector<VoiceLanguage> voice_languages() const;
    std::optional<std::uint32_t> find_voice_language(std::string_view name_or_id) const;
    // The language whose voices play and are replaced, as the game loads
    // the banks of one language only; none: every language is replaced and
    // the first loaded copy plays. It stays when the files are closed.
    void set_voice_language(std::optional<std::uint32_t> language);
    std::optional<std::uint32_t> voice_language() const noexcept { return voice_language_; }
    // The language of a copy, 0 for SFX.
    std::uint32_t copy_language(const MediaLocation& location) const;
    // The language of a loaded bank, 0 for SFX.
    std::uint32_t bank_language(const wwiser::Root& bank) const;
    // "ru" for its id; empty for 0 (SFX).
    std::string voice_language_name(std::uint32_t language) const;
    std::string_view known_voice_language_name(std::uint32_t language) const;
    // SFX, or the voice language if one is chosen.
    bool in_voice_language(const MediaLocation& location) const;
    // The copies replace_media replaces: with a package language only that
    // one in packages; else the copies in the scope's language (or the voice
    // language) and SFX ones. The language picks among the copies of a .wem:
    // one that has none in it is replaced where it is.
    std::vector<MediaLocation> copies_to_replace(std::int64_t id, const ReplaceScope& scope = {}) const;

    // ------------------------------------------------------------ banks in packages

    // The game's packages hold a copy of their loose bank. A package with a
    // copy of a loaded bank (byte for byte as loaded) gets the bank as it is
    // on save, and counts as changed with it.
    std::vector<FileRef> bank_packages(std::size_t bank) const;
    // The loaded bank an entry of the banks table is a copy of.
    std::optional<std::size_t> packed_bank(std::size_t package, const wwiser::PackageEntry& entry) const;
    // A changed bank whose copy in the package is saved with it.
    bool packed_copy_changed(std::size_t package, const wwiser::PackageEntry& entry) const;
    // The package (and its entry language id) a bank opened from a package entry lives in.
    std::optional<std::size_t> home_package(std::size_t bank) const;
    std::optional<std::pair<std::size_t, std::uint32_t>> home_packed_bank(std::size_t bank) const;
    // A bank entry of a package to open (load_packed_banks), named from the
    // names of the open banks or after its id; nothing if a loaded bank is
    // that entry already. The bytes are copied: it can be read elsewhere.
    std::optional<PackedBankInput> packed_bank_input(std::size_t package, const wwiser::PackageEntry& entry) const;
    // Every bank of the package that isn't loaded.
    std::vector<PackedBankInput> packed_bank_inputs(std::size_t package) const;
    // The folders of the open packages (NameSources::package_folders).
    std::vector<std::filesystem::path> package_folders() const;

    // ------------------------------------------------------------ editing

    // Replaces the copies of the .wem (copies_to_replace with `scope`); a
    // prefetched copy gets the start of the new file. Music tracks that
    // play it get its length (music_length.h), its sources its codec, and
    // in-memory sources whose bank doesn't keep it its size; these are
    // reverted with the .wem.
    // Returns the number of copies replaced.
    std::size_t replace_media(std::int64_t id, std::vector<std::uint8_t> data, const std::filesystem::path& source,
                              const ReplaceScope& scope = {});
    // The same for many .wem, the links rebuilt once. The number of copies
    // of each.
    std::vector<std::size_t> replace_media(std::vector<MediaReplacement> replacements);
    // A field or a part of one. Throws wwiser::Error if the value doesn't fit
    // it, LayoutChangedError if its object would read as other fields,
    // MediaOutsideDataError if a DIDX entry would point outside DATA.
    void set_field(const wwiser::FieldRef& field, wwiser::FieldValue value);
    // Several fields in one step of the undo history (the X and Y of a curve
    // point). Throws as set_field; the fields set before the one refused stay.
    struct FieldSetting {
        wwiser::FieldRef field;
        wwiser::FieldValue value;
    };
    void set_fields(std::span<const FieldSetting> settings);
    // A value in the bytes of a gap field (a plugin block the tree keeps as
    // bytes). Throws wwiser::Error if it doesn't fit there, LayoutChangedError
    // as set_field.
    void set_block_value(const wwiser::Field& field, const BlockValue& at, wwiser::FieldValue value);
    void set_matrix_reverb(const wwiser::Object& effect, std::string_view property, std::int64_t value);
    void set_reflect_curve(const wwiser::Object& effect, std::uint16_t curve, std::span<const ReflectPoint> points);
    // The weight of a sound in the playlist of a Random/Sequence container,
    // as Wwise shows it (weight_value); Random mode plays by the weights
    // while they differ (weight_flag_edit). Throws wwiser::Error if the
    // playlist has no weight for it or the weight is out of range.
    void set_weight(const wwiser::Object& container, std::int64_t sound, double weight);

    // Structure edits (core/variants.h). The bank is parsed again: pointers
    // into it from before are stale, the views are built anew.
    // A new sound in a Random/Sequence, Switch or Blend container, a copy of
    // the sound `like` playing `wem` (encoded like that sound's .wem), kept
    // in the bank, streamed from a package or both (prefetch: the bank keeps
    // as much of the start as it keeps of `like`, and at least the header).
    // Returns the id of the new sound.
    struct VariantOptions {
        std::optional<std::int64_t> switch_id;  // Switch: the switch that plays it
        wwiser::MediaStorage storage = wwiser::MediaStorage::Bank;
        std::optional<std::size_t> package;  // Prefetch, Streamed: index in packages()
        // The ids of the sound and its .wem, if they are free (a mod project
        // adds it again); else new ones.
        std::optional<std::int64_t> sound_id;
        std::optional<std::int64_t> media_id;
        std::string archive_source{};
    };
    std::int64_t add_variant(const wwiser::Object& container, const wwiser::Object& like,
                             std::vector<std::uint8_t> wem, const std::filesystem::path& source,
                             const VariantOptions& options);
    // The package a copy of `like` streams its .wem from: the one with the
    // .wem of `like`, else the one with a copy of the bank, else the one
    // named like the bank.
    std::optional<std::size_t> stream_package(const wwiser::Object& like) const;
    // With `drop_references` the other objects of the bank lose their
    // references to it (wwiser::drop_references): returned. A streamed .wem
    // stays in its package: other banks may play it.
    std::vector<wwiser::DroppedReference> remove_variant(const wwiser::Object& container, const wwiser::Object& sound,
                                                 bool drop_references);
    // Delete a copy in a bank or package only while no compatible open or unopened bank uses the ID.
    bool remove_unused_media(FileRef file, std::int64_t media, std::uint32_t language = 0);
    // The child of a Switch container played by the switch `to` instead of
    // `from` (0: by none).
    void move_switch_child(const wwiser::Object& container, const wwiser::Object& child, std::int64_t from,
                           std::int64_t to);
    // Interactive music (core/music_edit.h): transition rules of a music
    // switch or playlist, paths of a music switch's decision tree (a key per
    // argument, 0 any value).
    void copy_music_rule(const wwiser::Object& container, std::size_t index);
    void remove_music_rule(const wwiser::Object& container, std::size_t index);
    void add_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& keys,
                        std::int64_t audio_node);
    void move_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& from,
                         const std::vector<std::int64_t>& to);
    void remove_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& keys);
    // A property of the object's settings the bank leaves out, added with
    // `value` (core/prop_edit.h): `name` as property_table.h has it.
    void add_property(const wwiser::Object& object, std::string_view name, const wwiser::FieldValue& value);
    void remove_property(const wwiser::Object& object, std::string_view name);
    // The randomizer range of a property the bank leaves out, from `min` to `max`.
    void add_property_range(const wwiser::Object& object, std::string_view name, const wwiser::FieldValue& min,
                            const wwiser::FieldValue& max);
    // The property (PropAdded) or its range (RangeAdded) was added by a change not reverted.
    bool has_property_edit(const wwiser::Object& object, std::string_view name,
                        StructureEdit edit) const;
    // A point of a curve added before point `index`, or removed
    // (core/curve_edit.h); `count`: the field that counts the points
    // (Curve::count).
    void add_curve_point(const wwiser::Field& count, std::size_t index, double x, double stored_y);
    void remove_curve_point(const wwiser::Field& count, std::size_t index);
    // A child of a blend container played by its track `track` too, or no more.
    void add_track_child(const wwiser::Object& container, std::size_t track, std::int64_t child);
    void remove_track_child(const wwiser::Object& container, std::size_t track, std::int64_t child);
    // The child out of its container (or actor-mixer) of the bank and into
    // `to` (core/variants.h, with_child_moved), played by `switch_id` of a
    // Switch container.
    void move_child(const wwiser::Object& child, const wwiser::Object& to, std::optional<std::int64_t> switch_id);
    // The container or actor-mixer of the child in its bank, which it can be
    // moved out of; nullptr if none.
    const wwiser::Object* movable_parent(const wwiser::Object& child) const;
    // Objects of the open banks that refer to `id`.
    std::vector<wwiser::Reference> references(std::int64_t id) const;

    const std::vector<Change>& changes() const noexcept { return changes_; }
    // The later change to revert first, if there is one: a structure change
    // of the same bank, or any later change of the bank of a structure change.
    std::optional<std::size_t> revert_blocker(std::size_t change) const;
    // Revert blocker for every entry in changes() computed in a single O(C) pass.
    std::vector<std::optional<std::size_t>> revert_blockers() const;
    // Throw wwiser::Error if a change to revert is blocked; nothing is reverted then.
    void revert(std::size_t index);
    void revert_media(std::int64_t id);
    bool media_changed(std::int64_t id) const;
    bool file_changed(FileRef file) const;
    // The change of a value of the bank as it is now (not one made before a
    // later structure change of the bank).
    const Change* field_change(const wwiser::FieldRef& field) const;  // of the field's own value
    const Change* block_change(const wwiser::Field& field, std::size_t offset) const;
    // Files with changes, in the order of the changes, then the packages
    // with a copy of a changed bank.
    std::vector<FileRef> changed_files() const;
    // The files save() writes: the changed ones, without the banks that live
    // in a package (the package is written instead), and the banks whose
    // header the options write with another key.
    std::vector<FileRef> saved_files(const SaveOptions& options) const;
    bool unsaved() const noexcept { return unsaved_; }
    // Grows with every edit of the list of changes, undo and redo: a mod
    // project saved at one count is out of date at another.
    std::uint64_t edit_count() const noexcept { return edit_count_; }

    // Undo and redo of the edits (core/history.h): each edit, revert and
    // replacement is a step. Nothing if there is no step; throws
    // wwiser::Error if a step can't be done (the history is dropped then).
    // Closing files, clear() and saving in place drop the history.
    bool can_undo() const noexcept { return history_.can_undo(); }
    bool can_redo() const noexcept { return history_.can_redo(); }
    std::optional<StepSummary> undo();
    std::optional<StepSummary> redo();

    // Defers reindex() after media replacements until the outermost scope exits.
    class BatchReindex {
    public:
        explicit BatchReindex(Workspace& workspace) noexcept;
        ~BatchReindex();
        BatchReindex(const BatchReindex&) = delete;
        BatchReindex& operator=(const BatchReindex&) = delete;

    private:
        Workspace& workspace_;
    };

    std::vector<Issue> check(bool check_external = true) const;
    // Where save() writes a file.
    std::filesystem::path output_path(FileRef file, const SaveOptions& options) const;
    // How save() writes the bank headers: SaveOptions::bank_header, else
    // Encrypt with a key loaded and Keep without one.
    HeaderMode header_mode(const SaveOptions& options) const;
    // Writes the changed files. A changed bank that a package also holds (as
    // the game's packages do: a copy of the loose bank) goes into it too, and
    // the package is written: the game may load either.
    SaveReport save(const SaveOptions& options);

private:
    void reindex();
    void request_reindex();
    void check_references(std::vector<Issue>& issues, bool check_external = true) const;
    static void record_reference_changes(const wwiser::Root& before, const wwiser::Root& after, Change& change);
    static void record_field_reference_changes(const wwiser::FieldRef& field, const wwiser::FieldValue& original,
                                               Change& change);
    void index_hierarchy();
    void index_languages();
    std::vector<const wwiser::Root*> hierarchy_roots() const;
    std::uint32_t bank_language(std::size_t bank) const;
    bool in_language(const MediaLocation& location, std::optional<std::uint32_t> language) const;
    void log(wwiser::LogLevel level, std::string_view message) const;
    void apply_media(const MediaLocation& location, std::span<const std::uint8_t> data);
    void replace_copy(const MediaLocation& location, const SharedBytes& data, const std::filesystem::path& source,
                      const std::string& archive_source = {});
    std::size_t replace_copies(MediaReplacement replacement);
    void fit_music_length(std::int64_t id, std::span<const std::uint8_t> wem, std::span<const MediaLocation> replaced);
    void fit_codec(std::int64_t id, std::span<const std::uint8_t> wem, std::span<const MediaLocation> replaced);
    std::vector<MediaLocation> played_copies(const wwiser::MediaRef& source) const;
    bool source_uses_replaced(const wwiser::MediaRef& source, std::span<const MediaLocation> replaced) const;
    void fit_in_memory_size(std::int64_t id, std::span<const std::uint8_t> wem,
                            std::span<const MediaLocation> replaced);
    void record_field(const wwiser::FieldRef& field, wwiser::FieldValue value, std::int64_t media_id,
                      const std::optional<BlockValue>& block = std::nullopt);
    void insert_change(std::size_t index, Change change);
    void erase_change(std::size_t index, Change before);
    void update_change(std::size_t index, Change change);
    template <class Match>
    std::optional<std::size_t> live_field_change(std::size_t bank, Match match) const;
    std::optional<std::size_t> live_media_change(const MediaLocation& location) const;
    const Change* value_change(const wwiser::FieldRef& field, std::optional<std::size_t> offset) const;
    void switch_change(std::optional<Change>& from, std::optional<Change>& to);
    void switch_structure(std::optional<Change>& from, std::optional<Change>& to);
    void apply_edit(std::optional<Change>& from, std::optional<Change>& to, std::size_t index);
    template <class Apply>
    void replay(HistoryStep& step, Apply apply, bool backward);
    void revert_change(std::size_t index);
    std::vector<std::size_t> blockers(std::size_t index) const;
    std::uint32_t stream_language(std::size_t package, const wwiser::Object& like) const;
    std::size_t prefetch_size(const wwiser::Object& like, std::span<const std::uint8_t> wem) const;
    void add_streamed_media(std::size_t package, Change& change, const wwiser::Object& like,
                            std::span<const std::uint8_t> wem);
    void check_revert(std::span<const std::size_t> indices) const;
    std::vector<std::size_t> linked_changes(std::int64_t media) const;
    void replace_bank(std::size_t bank, std::unique_ptr<wwiser::Root> root, Change change);
    void put_bank(std::size_t bank, std::unique_ptr<wwiser::Root> root, Change change);
    // workspace_cancel.cpp: true if changes were dropped.
    bool drop_cancelled(std::size_t bank);
    bool drop_undone(std::size_t bank);
    std::size_t bank_of(const wwiser::Object& object) const;
    bool bank_changed(std::size_t bank) const;
    bool first_streamed_in_bank(const Change& change) const;
    bool unknown_value(const Change& change) const;
    void check_media_field(const Change& change, std::size_t index, std::unordered_set<const wwiser::Node*>& checked,
                           std::vector<Issue>& issues) const;
    void check_outside_media(const Change& change, std::size_t index, std::unordered_set<const wwiser::Node*>& checked,
                             std::vector<Issue>& issues) const;
    void check_media_sources(std::int64_t id, std::size_t index, std::unordered_set<const wwiser::Node*>& checked,
                             std::vector<Issue>& issues) const;
    void check_media_source(const wwiser::MediaRef& source, std::size_t index,
                            std::unordered_set<const wwiser::Node*>& checked, std::vector<Issue>& issues) const;
    std::vector<StreamedCopy> streamed_copies(const wwiser::MediaRef& source) const;
    std::vector<std::uint8_t> stored_part(const MediaLocation& location, std::span<const std::uint8_t> data) const;
    void record_media(const MediaLocation& location, SharedBytes original, SharedBytes stored, SharedBytes replacement,
                      const std::filesystem::path& source, const std::string& archive_source = {});
    // The banks, BankImages and packages reading from `file` load their bytes
    // into memory before `file` is replaced (`skip_package`: reloaded via commit_temp).
    void load_from_disk(const std::filesystem::path& file, std::optional<std::size_t> skip_package = std::nullopt);
    std::optional<std::string> verify_file(FileRef file, const std::filesystem::path& out,
                                           std::span<const std::uint8_t> key) const;
    struct Written {
        FileRef file;
        std::filesystem::path out;
        std::vector<std::uint8_t> key;  // banks: the header key they were written with
    };
    // Reads the written files again on all cores; the problems in the order of `files`.
    std::vector<std::string> verify_files(std::span<const Written> files) const;
    void find_packed_banks();
    std::vector<FileRef> with_home_banks(std::span<const FileRef> files) const;
    void add_home_bank(LoadedBank bank);
    // The header key of a bank's file or package copy as it is now: the one
    // `written` if any, else the one the bank was read with.
    std::span<const std::uint8_t> stored_key(std::size_t bank,
                                             const std::optional<std::vector<std::uint8_t>>& written) const;
    // The key `mode` writes a header stored with `stored` with.
    std::span<const std::uint8_t> header_key(HeaderMode mode, std::span<const std::uint8_t> stored) const;
    void update_packed_banks(HeaderMode mode, std::span<const FileRef> targets);

    wwiser::Logger logger_;
    wwiser::ParseOptions bank_options_{.search_xorpad = false};
    bool xorpad_recovered_ = false;
    std::vector<BankFile> banks_;
    std::vector<PackageFile> packages_;
    std::vector<MediaFile> media_;
    std::shared_ptr<wwiser::Names> names_;
    NameCoverage coverage_;
    std::unordered_map<const wwiser::Root*, std::size_t> bank_indices_;  // bank_index() as of reindex()
    std::unique_ptr<wwiser::Hierarchy> hierarchy_;
    std::vector<const wwiser::Root*> hierarchy_banks_;  // in the order hierarchy_ has them
    std::unordered_multimap<std::int64_t, MediaLocation> media_index_;
    std::unordered_multimap<std::int64_t, const wwiser::Object*> media_owners_;
    std::map<std::uint32_t, VoiceLanguage> language_names_;
    std::optional<std::uint32_t> voice_language_;
    std::vector<Change> changes_;
    History history_;
    // A loaded bank that a package holds byte for byte as loaded.
    struct PackedBank {
        std::size_t bank = 0;
        std::size_t package = 0;
        std::uint32_t language = 0;
        // The header key of the copy update_packed_banks put into the
        // package, if another than the one the bank was read with.
        std::optional<std::vector<std::uint8_t>> written_key;
        // Original package copy before update_packed_banks replaced it (loose banks only),
        // restored if the loose bank is closed while the package remains open.
        std::optional<std::vector<std::uint8_t>> original_bytes;
    };
    std::vector<PackedBank> packed_banks_;
    bool unsaved_ = false;
    std::uint64_t edit_count_ = 0;
    int reindex_defer_ = 0;
    bool reindex_pending_ = false;
};

}  // namespace wq
