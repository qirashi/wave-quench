#pragma once

#include "core/event_index.h"
#include "core/linked_files.h"
#include "core/loader.h"
#include "core/mod_project.h"
#include "core/workspace.h"

#include <wwiser/log.h>
#include <wwiser/references.h>

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>

#include <compare>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// The workspace of the window. Files are read and names loaded on a worker
// thread; edits are refused meanwhile, as the worker reads the open banks.

namespace wq::gui {

struct LoadJob;

struct LoadProblemKey {
    std::string path;
    std::optional<std::pair<std::uint64_t, std::uint32_t>> entry;  // bank ID and language in the package

    auto operator<=>(const LoadProblemKey&) const = default;
};

struct LoadProblem {
    wq::InputFile input;
    std::string reason;
    bool needs_xorpad = false;
};

class BankReparse;
Q_MOC_INCLUDE("bank_reparse.h")

class Session final : public QObject {
    Q_OBJECT

public:
    using RecoverXorpad = std::function<std::vector<wwiser::XorpadCandidate>()>;
    struct ChosenXorpad {
        std::vector<std::uint8_t> key;
        bool recovered = false;
        std::filesystem::path source{};
    };
    using ChooseXorpad = std::function<std::optional<ChosenXorpad>(bool replacing, const RecoverXorpad& recover)>;
    explicit Session(ChooseXorpad choose_xorpad, QObject* parent = nullptr);
    ~Session() override;

    const wq::Workspace& workspace() const noexcept { return workspace_; }
    // What each Switch value of an event plays by the Wwise reports.
    std::span<const wwiser::InfoSwitchNode> report_switches(std::uint32_t event) const {
        return names_.reports ? names_.reports->switches(event) : std::span<const wwiser::InfoSwitchNode>();
    }
    // How long an event plays by the Wwise reports.
    std::optional<wwiser::InfoDuration> report_duration(std::uint32_t event) const {
        return names_.reports ? names_.reports->duration(event) : std::nullopt;
    }
    bool busy() const noexcept { return watcher_ != nullptr; }
    const std::map<LoadProblemKey, LoadProblem>& load_problems() const noexcept { return load_problems_; }
    void retry_load_problems();

    // Files and folders; queued while a load is running.
    void open(const QStringList& paths);
    // The game's or a mod's sound folder in place of what is open: the
    // project. Refused while a load is running.
    void open_project(const QString& folder);
    // The folder of open_project, empty if none; its files are opened with
    // it as their wq::InputFile::base.
    const std::filesystem::path& project_folder() const noexcept { return project_folder_; }
    const std::filesystem::path& xorpad_source() const noexcept { return xorpad_source_; }
    // The mod project (core/mod_project.h): its file, empty until it is
    // saved or opened.
    const std::filesystem::path& mod_project_file() const noexcept { return mod_project_file_; }
    // Edits not kept in the mod project file: made since it was saved or
    // opened. Without a file, only if there are changes to lose.
    bool has_unsaved_edits() const noexcept {
        const bool edited = workspace_.edit_count() != saved_edit_count_;
        return xorpad_changed_ || (edited && (!mod_project_file_.empty() || !workspace_.changes().empty()));
    }
    // The files of the project in place of what is open; its changes are
    // applied once they are loaded (export_options_set). Refused while a
    // load is running.
    void open_mod_project(const QString& file);
    // The open files and the changes into `file`, with how the mod is
    // exported. An error as text.
    std::optional<QString> save_mod_project(const QString& file, const wq::SaveOptions& export_options);
    // Banks read for an edit (wq::load_sharing_banks), added with their
    // names now; the views are built anew (files_changed), then the files of
    // their streamed .wem are looked for. Ignored while a load runs.
    void add_banks(wq::LoadBatch batch);
    // Files found for the open banks (linked_files_found); queued the same way.
    void open_linked(const wq::LinkedFiles& linked);
    // The files of an event search (wq::EventIndex::opening), then the banks
    // kept in the packages among them; queued the same way.
    void open_found(std::vector<wq::InputFile> inputs, std::vector<wq::PackedBankRef> packed);
    // Banks kept in a package (wq::Workspace::packed_bank_input); refused
    // while a load is running.
    void open_packed_banks(std::size_t package, std::span<const wwiser::PackageEntry> entries);
    void close_all();
    // Some of the files (wq::Workspace::close); an error as text.
    std::optional<QString> close(std::span<const wq::FileRef> files);
    // The names of the open banks again, with the name bases that are on now.
    void reload_names();
    // The voice language (wq::Workspace::set_voice_language): one of the
    // open ones plays and is replaced, as the game has one. The choice is
    // kept in the settings for the next start; the views are built anew.
    // Refused while a load is running.
    void set_voice_language(const QString& name);
    // The language in use; empty if no open file has a language.
    const QString& voice_language() const noexcept { return voice_language_; }
    // What a name base can name in the open banks (wq::hashed_ids).
    const std::unordered_set<std::uint32_t>& hashed_ids() const noexcept { return hashed_ids_; }

    // Edits. Errors are returned as text and logged.
    // New .wem, already encoded (audio/batch_replace.h), for every copy of
    // each or only those of one language in packages; `copies` gets the
    // number of copies of each. After an error the ones before it stay.
    std::optional<QString> replace_media(std::vector<wq::MediaReplacement> replacements,
                                         std::vector<std::size_t>* copies = nullptr);
    std::optional<QString> set_field(const wwiser::FieldRef& field, wwiser::FieldValue value);
    // In one step of the undo history; after an error the ones before it stay.
    std::optional<QString> set_fields(std::span<const wq::Workspace::FieldSetting> settings);
    std::optional<QString> set_block_value(const wwiser::Field& field, const wq::BlockValue& at,
                                           wwiser::FieldValue value);
    std::optional<QString> set_matrix_reverb(const wwiser::Object& effect, std::string_view property,
                                             std::int64_t value);
    std::optional<QString> set_reflect_curve(const wwiser::Object& effect, std::uint16_t curve,
                                             std::span<const wq::ReflectPoint> points);
    std::optional<QString> set_weight(const wwiser::Object& container, std::int64_t sound, double weight);
    // Structure edits (core/variants.h). The bank is parsed again: the views
    // are built anew (files_changed), then `focus` names the object to show.
    // The objects passed are stale after the call.
    std::optional<QString> add_variant(const wwiser::Object& container, const wwiser::Object& like,
                                       wq::MediaReplacement wem, const wq::Workspace::VariantOptions& options);
    // `dropped` gets the references of other objects removed with it.
    std::optional<QString> remove_variant(const wwiser::Object& container, const wwiser::Object& sound,
                                          bool drop_references,
                                          std::vector<wwiser::DroppedReference>* dropped = nullptr);
    std::optional<QString> remove_unused_media(const wq::MediaLocation& copy);
    std::optional<QString> move_switch_child(const wwiser::Object& container, const wwiser::Object& child,
                                             std::int64_t from, std::int64_t to);
    // Music rules and decision tree paths (core/music_edit.h).
    std::optional<QString> copy_music_rule(const wwiser::Object& container, std::size_t index);
    std::optional<QString> remove_music_rule(const wwiser::Object& container, std::size_t index);
    std::optional<QString> add_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& keys,
                                          std::int64_t audio_node);
    std::optional<QString> move_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& from,
                                           const std::vector<std::int64_t>& to);
    std::optional<QString> remove_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& keys);
    // A property the bank leaves out (core/prop_edit.h), as a structure edit.
    std::optional<QString> add_property(const wwiser::Object& object, std::string_view name,
                                        const wwiser::FieldValue& value);
    std::optional<QString> remove_property(const wwiser::Object& object, std::string_view name);
    std::optional<QString> add_property_range(const wwiser::Object& object, std::string_view name,
                                              const wwiser::FieldValue& min, const wwiser::FieldValue& max);
    // Points of a curve (core/curve_edit.h): `count` is Curve::count.
    std::optional<QString> add_curve_point(const wwiser::Field& count, std::size_t index, double x, double stored_y);
    std::optional<QString> remove_curve_point(const wwiser::Field& count, std::size_t index);
    // The children a track of a blend container plays.
    std::optional<QString> add_track_child(const wwiser::Object& container, std::size_t track, std::int64_t child);
    std::optional<QString> remove_track_child(const wwiser::Object& container, std::size_t track, std::int64_t child);
    // The child into another container of its bank (Workspace::move_child);
    // `shown`: the object to show after it.
    std::optional<QString> move_child(const wwiser::Object& child, const wwiser::Object& to,
                                      std::optional<std::int64_t> switch_id, std::int64_t shown);
    // The values of game parameters the player plays with: the player
    // (Transport) keeps them, the curve graphs show them and ask for others.
    // The value set, else its default of Init.bnk, else 0, as the player picks.
    double game_parameter(std::int64_t id) const;
    void note_game_parameter(std::int64_t id, double value);  // the player took it
    void ask_game_parameter(std::int64_t id, double value) { emit game_parameter_asked(id, value); }
    void revert(std::size_t change);
    void revert_media(std::int64_t id);
    // The last edit or revert undone, or the last undone one done again
    // (wq::Workspace::undo); errors go to the log.
    void undo();
    void redo();
    wq::SaveReport save(const wq::SaveOptions& options);

    void log(wwiser::LogLevel level, const QString& text);
    // A logger for work on other threads: its lines come to `message` on this one.
    wwiser::Logger thread_logger();

signals:
    void busy_changed(bool busy);
    void files_changed();  // files were added, closed or parsed again: rebuild the views
    void property_structure_changed(const BankReparse& banks);  // rebind rows while the previous banks are still alive
    void voice_language_changed();
    // After a load: files next to the new banks with their streamed .wem
    // (wq::find_linked_files), to offer to open.
    void linked_files_found(const wq::LinkedFiles& linked);
    void focus(std::int64_t object);  // after a structure edit: the object to show
    void content_changed();           // an edit, a revert or a save: refresh them
    void message(wwiser::LogLevel level, const QString& text);
    void load_problems_changed();
    // How to export: the defaults for new files, a mod project's own once
    // it is applied.
    void export_options_set(const wq::SaveOptions& options);
    void game_parameter_changed(std::int64_t id, double value);
    void game_parameter_asked(std::int64_t id, double value);  // for the player to take

private:
    void clear();
    bool load_xorpad(const std::filesystem::path& folder, bool search_parent = true);
    void use_voice_language();
    void start_load(const QStringList& paths, std::vector<wq::InputFile> more = {});
    void start_job(std::vector<wq::InputFile> inputs, std::vector<wq::PackedBankInput> packed = {});
    void retry_failed_files(bool xorpad_only);
    std::pair<std::vector<wq::InputFile>, std::vector<wq::PackedBankInput>> failed_inputs(bool xorpad_only) const;
    void finish_load();
    bool update_load_problems(wq::LoadBatch& batch);
    using BankRoots = std::vector<std::shared_ptr<const wwiser::Root>>;
    BankRoots bank_roots() const;
    void finish_property_structure(const BankRoots& previous);
    void finish_step(const std::optional<wq::StepSummary>& step, const BankRoots& previous);
    void find_linked(std::span<const std::size_t> banks);
    void start_queued();
    void open_pending_packed();
    void apply_pending_project();
    void log_apply_results(const wq::ModProject& project, std::span<const wq::ApplyResult> results);
    bool refuse_while_busy();
    // `edit` returns the id of the object to show after it.
    template <class Edit>
    std::optional<QString> edit_structure(Edit edit, bool property_edit = false);

    wq::Workspace workspace_;
    ChooseXorpad choose_xorpad_;
    bool xorpad_changed_ = false;
    std::filesystem::path xorpad_source_;
    std::map<LoadProblemKey, LoadProblem> load_problems_;
    std::unordered_map<std::int64_t, double> game_parameters_;  // as the player has them
    std::filesystem::path project_folder_;
    std::filesystem::path mod_project_file_;
    std::uint64_t saved_edit_count_ = 0;
    std::filesystem::path preserved_game_folder_;
    std::vector<wq::ProjectFile> preserved_files_;
    std::vector<wq::PreservedChange> preserved_changes_;
    // A project being opened: applied when its files are loaded, after the
    // banks it needs from the packages.
    struct PendingProject {
        wq::ModProject project;
        bool packed_opened = false;
    };
    std::optional<PendingProject> pending_project_;
    QString chosen_voice_language_;  // as last chosen
    QString voice_language_;         // in use
    wq::NameSet names_;              // the names of the open banks, added to as more open
    QStringList queued_;
    std::vector<wq::InputFile> queued_inputs_;
    std::vector<wq::PackedBankRef> pending_packed_;  // opened once their packages are
    bool names_queued_ = false;
    std::unordered_set<std::uint32_t> hashed_ids_;
    std::unique_ptr<QFutureWatcher<std::shared_ptr<LoadJob>>> watcher_;
};

}  // namespace wq::gui
