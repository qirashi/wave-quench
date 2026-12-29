#include "session.h"

#include "bank_reparse.h"

#include "application.h"
#include "gui_text.h"
#include "name_base_store.h"
#include "open_dialogs.h"
#include "qt_text.h"

#include "audio/replacement.h"
#include "core/event_pick.h"
#include "core/name_bases.h"
#include "core/node_text.h"
#include "core/zip_archive.h"
#include "i18n/language.h"

#include <wwiser/hierarchy.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QMetaObject>
#include <QPointer>
#include <QSettings>
#include <QWidget>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <iterator>
#include <vector>

namespace wq::gui {

// What the worker produces: the new files and names for all banks.
struct LoadJob {
    wq::LoadBatch batch;
    wq::NameSet names;
    wq::NameCoverage coverage;
    std::unordered_set<std::uint32_t> hashed_ids;
    bool names_only = false;  // no files: the names again, with other bases
};

namespace {

const QString kVoiceLanguageKey = QStringLiteral("voice/language");

std::filesystem::path program_folder() {
    return to_path(QCoreApplication::applicationDirPath());
}

std::string voice_language_key(const wq::Workspace& workspace, std::uint32_t id) {
    const auto name = workspace.known_voice_language_name(id);
    return name.empty() ? std::to_string(id) : std::string(name);
}

// Where the names of the banks are looked up; the folders of the packages
// of `batch` are added to `package_folders`.
wq::NameSources name_sources(std::vector<std::filesystem::path> bases,
                             std::vector<std::filesystem::path> package_folders, const wq::LoadBatch& batch) {
    wq::NameSources sources;
    sources.lists.push_back(program_folder() / "wwnames.txt");
    sources.bases = std::move(bases);
    sources.package_folders = std::move(package_folders);
    sources.reports = true;
    for (const auto& package : batch.packages) {
        sources.package_folders.push_back(package.input.file.parent_path());
    }
    return sources;
}

}  // namespace

Session::Session(ChooseXorpad choose_xorpad, QObject* parent)
    : QObject(parent),
      workspace_(thread_logger()),
      choose_xorpad_(std::move(choose_xorpad)),
      chosen_voice_language_(settings().value(kVoiceLanguageKey).toString()) {}

Session::~Session() {
    if (watcher_) {
        watcher_->waitForFinished();  // the worker logs through this object
    }
}

wwiser::Logger Session::thread_logger() {
    QPointer<Session> self(this);
    return [self](wwiser::LogLevel level, std::string_view text) {
        if (level == wwiser::LogLevel::Debug) {
            return;
        }
        QMetaObject::invokeMethod(
            self.data(),
            [self, level, message = qs(text)] {
                if (self) {
                    emit self->message(level, message);
                }
            },
            Qt::QueuedConnection);
    };
}

void Session::log(wwiser::LogLevel level, const QString& text) {
    emit message(level, text);
}

bool Session::refuse_while_busy() {
    if (busy()) {
        log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
    }
    return busy();
}

void Session::open(const QStringList& paths) {
    if (busy()) {
        queued_ += paths;
        return;
    }
    start_load(paths);
}

void Session::open_linked(const wq::LinkedFiles& linked) {
    auto inputs = linked.inputs();
    if (busy()) {
        std::ranges::move(inputs, std::back_inserter(queued_inputs_));
        return;
    }
    start_load({}, std::move(inputs));
}

void Session::open_found(std::vector<wq::InputFile> inputs, std::vector<wq::PackedBankRef> packed) {
    std::ranges::move(packed, std::back_inserter(pending_packed_));
    if (busy()) {
        std::ranges::move(inputs, std::back_inserter(queued_inputs_));
        return;
    }
    if (inputs.empty()) {
        open_pending_packed();
        return;
    }
    start_load({}, std::move(inputs));
}

// The banks of pending_packed_ whose package is open now; the others are
// dropped: their package didn't load.
void Session::open_pending_packed() {
    auto inputs = wq::packed_inputs(workspace_, std::exchange(pending_packed_, {}));
    if (!inputs.empty()) {
        start_job({}, std::move(inputs));
    }
}

void Session::open_packed_banks(std::size_t package, std::span<const wwiser::PackageEntry> entries) {
    if (refuse_while_busy()) {
        return;
    }
    std::vector<wq::PackedBankInput> inputs;
    for (const auto& entry : entries) {
        if (auto input = workspace_.packed_bank_input(package, entry)) {
            inputs.push_back(std::move(*input));
        }
    }
    if (inputs.empty()) {
        log(wwiser::LogLevel::Info, tx(Text::SessionTheseBanksAreOpenAlready));
        return;
    }
    log(wwiser::LogLevel::Info,
        tx(Text::SessionOpeningBanksFromPackage).arg(qs(workspace_.file_name({wq::FileKind::Package, package}))));
    start_job({}, std::move(inputs));
}

bool Session::load_xorpad(const std::filesystem::path& folder, bool search_parent) {
    std::filesystem::path source;
    if (auto key = wq::find_xorpad(folder, &source, search_parent)) {
        workspace_.set_xorpad(std::move(key));
        xorpad_source_ = source;
        log(wwiser::LogLevel::Info, tx(Text::SessionXorpadLoadedFrom).arg(QDir::toNativeSeparators(qs(source))));
        return true;
    }
    return false;
}

void Session::start_load(const QStringList& paths, std::vector<wq::InputFile> more) {
    std::vector<std::filesystem::path> files;
    for (const QString& path : paths) {
        files.push_back(to_path(QDir::fromNativeSeparators(path)));
    }
    std::vector<wq::InputFile> inputs;
    for (const auto& file : files) {
        try {
            std::ranges::move(wq::collect_inputs(std::span(&file, 1)), std::back_inserter(inputs));
        } catch (const std::filesystem::filesystem_error& e) {
            log(wwiser::LogLevel::Error, qs(e.what()));
        }
    }
    std::ranges::move(more, std::back_inserter(inputs));
    if (inputs.empty()) {
        log(wwiser::LogLevel::Warning, tx(Text::SessionNoBnkPckOrWemFiles));
        return;
    }
    log(wwiser::LogLevel::Info, tx(Text::SessionLoadingFiles).arg(inputs.size()));
    start_job(std::move(inputs));
}

void Session::retry_load_problems() {
    if (busy() || load_problems_.empty()) {
        return;
    }
    if (mod_project_file_.empty() && !workspace_.bank_options().xorpad) {
        load_xorpad(project_folder_);
    }
    retry_failed_files(false);
}

std::pair<std::vector<wq::InputFile>, std::vector<wq::PackedBankInput>> Session::failed_inputs(bool xorpad_only) const {
    std::vector<wq::InputFile> files;
    std::vector<wq::PackedBankInput> packed;
    for (const auto& [key, problem] : load_problems_) {
        if (!key.entry && (!xorpad_only || problem.needs_xorpad)) {
            files.push_back(problem.input);
        }
    }
    for (std::size_t index = 0; index < workspace_.packages().size(); ++index) {
        const auto& package = workspace_.packages()[index];
        LoadProblemKey key{wq::file_key(package.input.file)};
        for (const auto& entry : package.package->entries(wwiser::PackageTable::Banks)) {
            key.entry.emplace(entry.id, entry.language_id);
            const auto problem = load_problems_.find(key);
            if (problem != load_problems_.end() && (!xorpad_only || problem->second.needs_xorpad)) {
                if (auto input = workspace_.packed_bank_input(index, entry)) {
                    packed.push_back(std::move(*input));
                }
            }
        }
    }
    return {std::move(files), std::move(packed)};
}

void Session::retry_failed_files(bool xorpad_only) {
    auto [files, packed] = failed_inputs(xorpad_only);
    if (!files.empty() || !packed.empty()) {
        start_job(std::move(files), std::move(packed));
    }
}

void Session::reload_names() {
    if (busy()) {
        names_queued_ = true;
        return;
    }
    if (workspace_.banks().empty() && workspace_.packages().empty() && workspace_.media_files().empty()) {
        return;
    }
    start_job({});
}

// New files get their names added to a copy of the names in use: only their
// own companion files are read. A reload of the names reads everything.
void Session::start_job(std::vector<wq::InputFile> inputs, std::vector<wq::PackedBankInput> packed) {
    names_queued_ = false;
    if (project_folder_.empty() && mod_project_file_.empty() && !workspace_.bank_options().xorpad) {
        for (const auto& input : inputs) {
            const auto folder = input.file.has_parent_path() ? input.file.parent_path() : std::filesystem::path{"."};
            if (input.kind == wq::FileKind::Bank && !input.in_folder && load_xorpad(folder, false)) {
                break;
            }
        }
    }
    const auto existing = workspace_.roots();
    const auto package_folders = workspace_.package_folders();
    const auto logger = thread_logger();
    const auto bank_options = workspace_.bank_options();
    const bool names_only = inputs.empty() && packed.empty();
    // copied here: the views look names up meanwhile, and lookups add names
    auto names = names_only ? wq::NameSet{} : names_.copy();

    watcher_ = std::make_unique<QFutureWatcher<std::shared_ptr<LoadJob>>>();
    connect(watcher_.get(), &QFutureWatcherBase::finished, this, &Session::finish_load);
    watcher_->setFuture(
        QtConcurrent::run([inputs = std::move(inputs), packed = std::move(packed), existing, package_folders, logger,
                           bases = enabled_base_files(), names = std::move(names), names_only, bank_options]() mutable {
            auto job = std::make_shared<LoadJob>();
            job->names_only = names_only;
            job->batch = wq::load_inputs(inputs, logger, bank_options);
            auto from_packages = wq::load_packed_banks(packed, logger, bank_options);
            for (auto& bank : from_packages.banks) {
                job->batch.banks.push_back(std::move(bank));
            }
            std::ranges::move(from_packages.failures, std::back_inserter(job->batch.failures));

            std::vector<const wwiser::Root*> added;
            for (const auto& bank : job->batch.banks) {
                added.push_back(bank.root.get());
            }
            std::vector<const wwiser::Root*> banks = existing;
            banks.insert(banks.end(), added.begin(), added.end());
            const auto sources = name_sources(std::move(bases), package_folders, job->batch);
            if (names.names) {
                wq::add_names(names, added, sources, logger);
                job->names = std::move(names);
            } else {
                job->names = wq::load_names(banks, sources, logger);
            }
            job->coverage = wq::name_coverage(banks, *job->names.names);
            job->hashed_ids = wq::hashed_ids(banks);
            return job;
        }));
    emit busy_changed(true);
}

void Session::finish_load() {
    const auto job = watcher_->result();
    hashed_ids_ = std::move(job->hashed_ids);
    names_ = std::move(job->names);
    if (job->names_only) {
        watcher_.reset();
        workspace_.set_names(names_.names, job->coverage);
        log(wwiser::LogLevel::Info,
            job->coverage.events_total != 0
                ? tx(Text::SessionNamesUpdatedWithEvents)
                      .arg(job->coverage.named)
                      .arg(job->coverage.total)
                      .arg(job->coverage.events_named)
                      .arg(job->coverage.events_total)
                : tx(Text::SessionNamesUpdatedOfObjectsHaveA).arg(job->coverage.named).arg(job->coverage.total));
        use_voice_language();
        emit files_changed();
        start_queued();
        return;
    }
    const auto banks = job->batch.banks.size();
    const auto packages = job->batch.packages.size();
    const auto media = job->batch.media.size();
    const auto failed = job->batch.failures.size();
    const bool needs_xorpad = std::ranges::any_of(job->batch.failures, &wq::LoadFailure::needs_xorpad);
    const bool problems_changed = update_load_problems(job->batch);
    const auto added = workspace_.add(std::move(job->batch));
    workspace_.set_names(names_.names, job->coverage);
    if (problems_changed) {
        emit load_problems_changed();
    }

    QString summary = tx(Text::SessionLoadedBanksPackagesWem).arg(banks).arg(packages).arg(media);
    if (failed != 0) {
        summary += tx(Text::SessionWithErrors).arg(failed);
    }
    log(failed != 0 ? wwiser::LogLevel::Warning : wwiser::LogLevel::Info, summary);
    use_voice_language();
    emit files_changed();
    bool retry_xorpad = false;
    if (needs_xorpad && problems_changed) {
        const auto recover = [this] {
            const auto [files, packed] = failed_inputs(true);
            return wq::recover_xorpad(files, packed);
        };
        auto chosen = choose_xorpad_(workspace_.bank_options().xorpad.has_value(), recover);
        if (chosen &&
            (chosen->key != workspace_.bank_options().xorpad || chosen->recovered != workspace_.xorpad_recovered())) {
            workspace_.set_xorpad(std::move(chosen->key), chosen->recovered);
            xorpad_source_ = chosen->recovered ? std::filesystem::path{} : std::move(chosen->source);
            xorpad_changed_ = true;
            retry_xorpad = true;
        } else if (pending_project_) {
            watcher_.reset();
            clear();
            log(wwiser::LogLevel::Warning, tx(Text::SessionModProjectXorpadCanceled));
            emit files_changed();
            start_queued();
            return;
        }
    }
    watcher_.reset();
    find_linked(added);
    if (retry_xorpad) {
        retry_failed_files(true);
    }
    if (!busy()) {
        start_queued();
    }
}

bool Session::update_load_problems(wq::LoadBatch& batch) {
    if (batch.failures.empty() && load_problems_.empty()) {
        return false;
    }
    const auto key_for = [this](const wq::InputFile& input, const std::optional<wq::PackedSlot>& packed) {
        return packed ? LoadProblemKey{wq::file_key(workspace_.packages().at(packed->package).input.file),
                                       std::pair{packed->id, packed->language}}
                      : LoadProblemKey{wq::file_key(input.file)};
    };

    bool changed = false;
    const auto open = batch.failures.empty() ? std::unordered_set<std::string>{} : workspace_.open_files();
    for (auto& failure : batch.failures) {
        auto key = key_for(failure.input, failure.packed);
        if (key.entry || !open.contains(key.path)) {
            if (failure.needs_xorpad) {
                failure.reason = tx(Text::SessionMissingXorpad).toStdString();
            }
            load_problems_.insert_or_assign(
                std::move(key), LoadProblem{std::move(failure.input), std::move(failure.reason), failure.needs_xorpad});
            changed = true;
        }
    }
    for (const auto& bank : batch.banks) {
        changed |= load_problems_.erase(key_for(bank.input, bank.packed)) != 0;
    }
    for (const auto& package : batch.packages) {
        changed |= load_problems_.erase(key_for(package.input, std::nullopt)) != 0;
    }
    for (const auto& media : batch.media) {
        changed |= load_problems_.erase(key_for(media.input, std::nullopt)) != 0;
    }
    return changed;
}

void Session::add_banks(wq::LoadBatch batch) {
    if (busy() || batch.banks.empty()) {
        return;
    }
    if (names_.names) {
        std::vector<const wwiser::Root*> added;
        for (const auto& bank : batch.banks) {
            added.push_back(bank.root.get());
        }
        auto names = names_.copy();  // lookups of the views add to the names in use
        wq::add_names(names, added, name_sources(enabled_base_files(), workspace_.package_folders(), batch),
                      thread_logger());
        names_ = std::move(names);
    }
    const bool problems_changed = update_load_problems(batch);
    const auto banks = workspace_.add(std::move(batch));
    if (names_.names) {
        workspace_.set_names(names_.names, wq::name_coverage(workspace_.roots(), *names_.names));
    }
    hashed_ids_ = wq::hashed_ids(workspace_.roots());
    if (problems_changed) {
        emit load_problems_changed();
    }
    use_voice_language();
    log(wwiser::LogLevel::Info, tx(Text::SessionOpenedBanksWithTheWem).arg(banks.size()));
    emit files_changed();
    find_linked(banks);
}

void Session::find_linked(std::span<const std::size_t> banks) {
    if (banks.empty()) {
        return;
    }
    const auto linked = wq::find_linked_files(workspace_, banks, thread_logger());
    if (!linked.empty()) {
        emit linked_files_found(linked);
    } else if (linked.missing != 0) {
        log(wwiser::LogLevel::Info, tx(Text::SessionLinkedNotFound).arg(linked.missing));
    }
}

// A load picks the bases that are on when it starts: a reload of the names
// waits only if no load follows.
void Session::start_queued() {
    if (!queued_.isEmpty() || !queued_inputs_.empty()) {
        start_load(std::exchange(queued_, {}), std::exchange(queued_inputs_, {}));
    }
    if (!busy() && !pending_packed_.empty()) {
        open_pending_packed();
    }
    if (!busy() && names_queued_) {
        reload_names();
    }
    if (!busy() && pending_project_) {
        apply_pending_project();
    }
    if (!busy()) {
        emit busy_changed(false);
    }
}

void Session::open_mod_project(const QString& file) {
    if (refuse_while_busy()) {
        return;
    }
    // Absolute: the folders in the project are relative to its file, and a
    // program started by a file association may get a relative path.
    const auto path = to_path(QDir::fromNativeSeparators(QFileInfo(file).absoluteFilePath()));
    wq::ModProject project;
    std::vector<wq::InputFile> inputs;
    try {
        const wq::ZipReader archive(path);
        project = wq::read_mod_project(archive, path);

        if (!project.game_folder.empty() && !QFileInfo(qs(project.game_folder)).isDir()) {
            auto* window = qobject_cast<QWidget*>(parent());
            const auto title = tx(Text::MainOpenModProjectTitle);
            if (QMessageBox::question(window, title,
                                      tx(Text::SessionModProjectGameFolderMissing).arg(qs(project.game_folder))) !=
                QMessageBox::Yes) {
                return;
            }
            const auto chosen = choose_folder(window, title, QFileInfo(file).absolutePath());
            if (chosen.isEmpty()) {
                return;
            }
            project.game_folder = to_path(chosen);
            if (!QFileInfo(qs(project.mod_folder)).isDir()) {
                project.mod_folder.clear();
            }
        }
        inputs = wq::project_inputs(project);
    } catch (const std::exception& e) {
        log(wwiser::LogLevel::Error, tx(Text::SessionModProjectNotOpened).arg(qs(e.what())));
        return;
    }
    if (inputs.empty()) {
        log(wwiser::LogLevel::Warning, tx(Text::SessionNoBnkPckOrWemFiles));
        return;
    }
    clear();
    mod_project_file_ = path;
    if (!project.xorpad.empty()) {
        workspace_.set_xorpad(std::move(project.xorpad), project.xorpad_recovered);
        xorpad_source_ = project.xorpad_recovered ? std::filesystem::path{} : path;
        log(wwiser::LogLevel::Info, tx(Text::SessionXorpadLoadedFrom).arg(QDir::toNativeSeparators(qs(path))));
    }
    if (project.whole_folder) {
        project_folder_ = project.game_folder;
    }
    if (!project.voice_language.empty()) {
        chosen_voice_language_ = qs(project.voice_language);
    }
    emit files_changed();
    pending_project_ = PendingProject{std::move(project)};
    log(wwiser::LogLevel::Info, tx(Text::SessionLoadingFiles).arg(inputs.size()));
    start_job(std::move(inputs));
}

// Once the files of the project are loaded: the banks it needs from the
// packages, then its changes.
void Session::apply_pending_project() {
    if (!pending_project_->packed_opened) {
        pending_project_->packed_opened = true;
        if (auto packed = wq::missing_packed_banks(workspace_, pending_project_->project); !packed.empty()) {
            start_job({}, std::move(packed));
            return;
        }
    }
    const auto project = std::move(pending_project_->project);
    pending_project_.reset();
    try {
        const wq::ZipReader archive(mod_project_file_);
        const auto results = wq::apply_mod_project(workspace_, project, archive, wq::audio::encode_replacement);
        preserved_game_folder_ = project.game_folder;
        preserved_files_.clear();
        for (const auto& file : project.files) {
            if (!wq::find_project_file(workspace_, project.game_folder, file)) {
                preserved_files_.push_back(file);
            }
        }
        preserved_changes_.clear();
        std::size_t applied_count = 0;
        for (const auto& result : results) {
            if (result.status == wq::ApplyStatus::Skipped) {
                preserved_changes_.push_back({applied_count, project.changes.at(result.record)});
            } else {
                ++applied_count;
            }
        }
        log_apply_results(project, results);
    } catch (const std::exception& e) {
        log(wwiser::LogLevel::Error, tx(Text::SessionModProjectNotOpened).arg(qs(e.what())));
    }
    saved_edit_count_ = workspace_.edit_count();
    emit files_changed();
    emit content_changed();
    emit export_options_set(wq::export_options(project));
}

void Session::log_apply_results(const wq::ModProject& project, std::span<const wq::ApplyResult> results) {
    const auto reason_text = [](const wq::ApplyResult& result) {
        switch (result.reason) {
            case wq::ApplyReason::None: return QString();
            case wq::ApplyReason::FileMissing: return tx(Text::SessionApplyFileMissing);
            case wq::ApplyReason::ObjectMissing: return tx(Text::SessionApplyObjectMissing);
            case wq::ApplyReason::FieldMissing: return tx(Text::SessionApplyFieldMissing);
            case wq::ApplyReason::LayoutChanged: return tx(Text::SessionApplyLayoutChanged);
            case wq::ApplyReason::OriginalChanged: return tx(Text::SessionApplyOriginalChanged);
            case wq::ApplyReason::Reencoded: return tx(Text::SessionApplyReencoded);
            case wq::ApplyReason::IdChanged: return tx(Text::SessionApplyIdChanged).arg(qs(result.detail));
            case wq::ApplyReason::MediaStillUsed: return tx(Text::ChangesMediaStillUsed);
            case wq::ApplyReason::Failed: return tx(Text::SessionApplyFailed).arg(qs(result.detail));
        }
        return QString();
    };
    std::size_t applied = 0;
    for (const auto& result : results) {
        if (result.status == wq::ApplyStatus::Applied) {
            ++applied;
            continue;
        }
        const bool skipped = result.status == wq::ApplyStatus::Skipped;
        const QString file = qs(project.changes.at(result.record).file.path);
        log(wwiser::LogLevel::Warning,
            tx(skipped ? Text::SessionModProjectChangeSkipped : Text::SessionModProjectChangeWarning)
                .arg(result.record + 1)
                .arg(file, reason_text(result)));
    }
    log(applied == results.size() ? wwiser::LogLevel::Info : wwiser::LogLevel::Warning,
        tx(Text::SessionModProjectApplied).arg(qs(mod_project_file_.filename())).arg(applied).arg(results.size()));
}

std::optional<QString> Session::save_mod_project(const QString& file, const wq::SaveOptions& export_options) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    const auto path = to_path(QDir::fromNativeSeparators(file));
    wq::ProjectSource source;
    source.whole_folder = !project_folder_.empty();
    source.game_folder = source.whole_folder ? project_folder_ : wq::common_folder(workspace_);
    source.export_options = export_options;
    if (const auto id = workspace_.voice_language()) {
        source.voice_language = voice_language_key(workspace_, *id);
    }
    source.previous = mod_project_file_;
    source.preserved_game_folder = preserved_game_folder_;
    source.preserved_files = preserved_files_;
    source.preserved_changes = preserved_changes_;
    std::vector<std::filesystem::path> missing;
    try {
        wq::save_mod_project(workspace_, source, path, missing);
    } catch (const std::exception& e) {
        const QString text = tx(Text::SessionModProjectNotSaved).arg(qs(e.what()));
        log(wwiser::LogLevel::Error, text);
        return text;
    }
    for (const auto& sound : missing) {
        log(wwiser::LogLevel::Warning,
            tx(Text::SessionModProjectSourceMissing).arg(QDir::toNativeSeparators(qs(sound))));
    }
    mod_project_file_ = path;
    saved_edit_count_ = workspace_.edit_count();
    xorpad_changed_ = false;
    log(wwiser::LogLevel::Info, tx(Text::SessionModProjectSaved).arg(QDir::toNativeSeparators(file)));
    emit content_changed();
    return std::nullopt;
}

void Session::open_project(const QString& folder) {
    if (refuse_while_busy()) {
        return;
    }
    clear();
    project_folder_ = to_path(QDir::fromNativeSeparators(folder));
    load_xorpad(project_folder_);
    emit files_changed();
    start_load({folder});
}

void Session::close_all() {
    if (refuse_while_busy()) {
        return;
    }
    clear();
    emit files_changed();
}

void Session::set_voice_language(const QString& name) {
    if (name == voice_language_ || refuse_while_busy()) {
        return;
    }
    const auto id = workspace_.find_voice_language(name.toStdString());
    if (!id) {
        return;
    }
    chosen_voice_language_ = qs(voice_language_key(workspace_, *id));
    settings().setValue(kVoiceLanguageKey, chosen_voice_language_);
    voice_language_ = qs(workspace_.voice_language_name(*id));
    workspace_.set_voice_language(id);
    log(wwiser::LogLevel::Info, tx(Text::MainVoiceLanguageIs).arg(voice_language_));
    emit voice_language_changed();
}

// After the open files change: one of their languages, as the game has one.
void Session::use_voice_language() {
    auto id = workspace_.find_voice_language(chosen_voice_language_.toStdString());
    if (!id) {
        const auto interface = wq::i18n::code(ui_language());
        id = workspace_.find_voice_language(interface);
        if (!id) {
            const auto languages = workspace_.voice_languages();
            const auto found = std::ranges::find_if(languages, [interface](const wq::VoiceLanguage& language) {
                return language.verified && qs(language.name).startsWith(qs(interface), Qt::CaseInsensitive);
            });
            if (found != languages.end()) {
                id = found->id;
            } else if (!languages.empty()) {
                id = languages.front().id;
            }
        }
    }
    voice_language_ = id ? qs(workspace_.voice_language_name(*id)) : QString();
    workspace_.set_voice_language(id);
}

void Session::clear() {
    workspace_.clear();
    xorpad_changed_ = false;
    xorpad_source_.clear();
    if (!load_problems_.empty()) {
        load_problems_.clear();
        emit load_problems_changed();
    }
    saved_edit_count_ = workspace_.edit_count();
    mod_project_file_.clear();
    preserved_game_folder_.clear();
    preserved_files_.clear();
    preserved_changes_.clear();
    pending_project_.reset();
    project_folder_.clear();
    names_ = {};
    hashed_ids_.clear();
    use_voice_language();
    emit export_options_set(wq::SaveOptions{});
}

std::optional<QString> Session::close(std::span<const wq::FileRef> files) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    if (!workspace_.can_close(files)) {
        return tx(Text::SessionUnsavedChangesKeepFileOpen);
    }
    try {
        workspace_.close(files);
    } catch (const std::exception& e) {
        log(wwiser::LogLevel::Error, qs(e.what()));
        return qs(e.what());
    }
    if (workspace_.empty()) {
        clear();
        emit files_changed();
        return std::nullopt;
    }
    if (!load_problems_.empty()) {
        const auto open = workspace_.open_files();
        if (std::erase_if(load_problems_, [&open](const auto& problem) {
                return problem.first.entry && !open.contains(problem.first.path);
            }) != 0) {
            emit load_problems_changed();
        }
    }
    hashed_ids_ = wq::hashed_ids(workspace_.roots());
    use_voice_language();
    emit files_changed();
    return std::nullopt;
}

std::optional<QString> Session::replace_media(std::vector<wq::MediaReplacement> replacements,
                                              std::vector<std::size_t>* copies) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    std::optional<QString> error;
    try {
        auto counts = workspace_.replace_media(std::move(replacements));
        if (copies) {
            *copies = std::move(counts);
        }
    } catch (const std::exception& e) {
        error = qs(e.what());
        log(wwiser::LogLevel::Error, *error);
    }
    emit content_changed();
    return error;
}

std::optional<QString> Session::set_field(const wwiser::FieldRef& field, wwiser::FieldValue value) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    try {
        workspace_.set_field(field, std::move(value));
    } catch (const wq::LayoutChangedError&) {
        return tx(Text::FieldEditChangesLayout);
    } catch (const wq::MediaOutsideDataError&) {
        return tx(Text::FieldEditMediaOutsideData);
    } catch (const std::exception& e) {
        return qs(e.what());
    }
    emit content_changed();
    return std::nullopt;
}

std::optional<QString> Session::set_fields(std::span<const wq::Workspace::FieldSetting> settings) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    std::optional<QString> error;
    try {
        workspace_.set_fields(settings);
    } catch (const wq::LayoutChangedError&) {
        error = tx(Text::FieldEditChangesLayout);
    } catch (const std::exception& e) {
        error = qs(e.what());
    }
    emit content_changed();  // the fields before a refused one are set
    return error;
}

std::optional<QString> Session::add_property(const wwiser::Object& object, std::string_view name,
                                             const wwiser::FieldValue& value) {
    const auto id = wwiser::Hierarchy::id(object).value_or(0);
    return edit_structure(
        [&] {
            workspace_.add_property(object, name, value);
            return id;
        },
        true);
}

std::optional<QString> Session::remove_property(const wwiser::Object& object, std::string_view name) {
    const auto id = wwiser::Hierarchy::id(object).value_or(0);
    return edit_structure(
        [&] {
            workspace_.remove_property(object, name);
            return id;
        },
        true);
}

double Session::game_parameter(std::int64_t id) const {
    if (const auto found = game_parameters_.find(id); found != game_parameters_.end()) {
        return found->second;
    }
    wq::GameValues game;
    wq::read_game_settings(workspace_.roots(), game);
    const auto found = game.parameter_defaults.find(id);
    return found != game.parameter_defaults.end() ? found->second : 0.0;
}

void Session::note_game_parameter(std::int64_t id, double value) {
    game_parameters_[id] = value;
    emit game_parameter_changed(id, value);
}

std::optional<QString> Session::add_property_range(const wwiser::Object& object, std::string_view name,
                                                   const wwiser::FieldValue& min, const wwiser::FieldValue& max) {
    const auto id = wwiser::Hierarchy::id(object).value_or(0);
    return edit_structure(
        [&] {
            workspace_.add_property_range(object, name, min, max);
            return id;
        },
        true);
}

namespace {

// The HIRC object a field is in, 0 if none.
std::int64_t owner_id(const wwiser::Field& field) {
    const auto* owner = wq::field_owner(field);
    return owner ? wwiser::Hierarchy::id(*owner).value_or(0) : 0;
}

}  // namespace

std::optional<QString> Session::add_curve_point(const wwiser::Field& count, std::size_t index, double x,
                                                double stored_y) {
    const auto id = owner_id(count);
    return edit_structure([&] {
        workspace_.add_curve_point(count, index, x, stored_y);
        return id;
    });
}

std::optional<QString> Session::remove_curve_point(const wwiser::Field& count, std::size_t index) {
    const auto id = owner_id(count);
    return edit_structure([&] {
        workspace_.remove_curve_point(count, index);
        return id;
    });
}

std::optional<QString> Session::add_track_child(const wwiser::Object& container, std::size_t track,
                                                std::int64_t child) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        workspace_.add_track_child(container, track, child);
        return id;
    });
}

std::optional<QString> Session::remove_track_child(const wwiser::Object& container, std::size_t track,
                                                   std::int64_t child) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        workspace_.remove_track_child(container, track, child);
        return id;
    });
}

std::optional<QString> Session::move_child(const wwiser::Object& child, const wwiser::Object& to,
                                           std::optional<std::int64_t> switch_id, std::int64_t shown) {
    return edit_structure([&] {
        workspace_.move_child(child, to, switch_id);
        return shown;
    });
}

std::optional<QString> Session::set_block_value(const wwiser::Field& field, const wq::BlockValue& at,
                                                wwiser::FieldValue value) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    try {
        workspace_.set_block_value(field, at, std::move(value));
    } catch (const wq::LayoutChangedError&) {
        return tx(Text::FieldEditChangesLayout);
    } catch (const std::exception& e) {
        return qs(e.what());
    }
    emit content_changed();
    return std::nullopt;
}

std::optional<QString> Session::set_weight(const wwiser::Object& container, std::int64_t sound, double weight) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    try {
        workspace_.set_weight(container, sound, weight);
    } catch (const std::exception& e) {
        return qs(e.what());
    }
    emit content_changed();
    return std::nullopt;
}

template <class Edit>
std::optional<QString> Session::edit_structure(Edit edit, bool property_edit) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    const auto previous = property_edit ? bank_roots() : BankRoots{};
    std::int64_t focus_id = 0;
    try {
        focus_id = edit();
    } catch (const std::exception& e) {
        const QString error = qs(e.what());
        log(wwiser::LogLevel::Error, error);
        if (property_edit && !std::ranges::equal(previous, workspace_.banks(), {}, {}, &wq::BankFile::root)) {
            finish_property_structure(previous);
        }
        return error;
    }
    if (property_edit) {
        finish_property_structure(previous);
    } else {
        emit files_changed();
        emit focus(focus_id);
    }
    return std::nullopt;
}

std::optional<QString> Session::set_matrix_reverb(const wwiser::Object& effect, std::string_view property,
                                                  std::int64_t value) {
    const auto id = wwiser::Hierarchy::id(effect).value_or(0);
    return edit_structure(
        [&] {
            workspace_.set_matrix_reverb(effect, property, value);
            return id;
        },
        true);
}

std::optional<QString> Session::set_reflect_curve(const wwiser::Object& effect, std::uint16_t curve,
                                                  std::span<const wq::ReflectPoint> points) {
    const auto id = wwiser::Hierarchy::id(effect).value_or(0);
    return edit_structure(
        [&] {
            workspace_.set_reflect_curve(effect, curve, points);
            return id;
        },
        true);
}

std::optional<QString> Session::add_variant(const wwiser::Object& container, const wwiser::Object& like,
                                            wq::MediaReplacement wem, const wq::Workspace::VariantOptions& options) {
    return edit_structure(
        [&] { return workspace_.add_variant(container, like, std::move(wem.data), wem.source, options); });
}

std::optional<QString> Session::move_switch_child(const wwiser::Object& container, const wwiser::Object& child,
                                                  std::int64_t from, std::int64_t to) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        workspace_.move_switch_child(container, child, from, to);
        return id;
    });
}

std::optional<QString> Session::copy_music_rule(const wwiser::Object& container, std::size_t index) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        workspace_.copy_music_rule(container, index);
        return id;
    });
}

std::optional<QString> Session::remove_music_rule(const wwiser::Object& container, std::size_t index) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        workspace_.remove_music_rule(container, index);
        return id;
    });
}

std::optional<QString> Session::add_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& keys,
                                               std::int64_t audio_node) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        workspace_.add_music_path(container, keys, audio_node);
        return id;
    });
}

std::optional<QString> Session::move_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& from,
                                                const std::vector<std::int64_t>& to) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        workspace_.move_music_path(container, from, to);
        return id;
    });
}

std::optional<QString> Session::remove_music_path(const wwiser::Object& container,
                                                  const std::vector<std::int64_t>& keys) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        workspace_.remove_music_path(container, keys);
        return id;
    });
}

std::optional<QString> Session::remove_variant(const wwiser::Object& container, const wwiser::Object& sound,
                                               bool drop_references, std::vector<wwiser::DroppedReference>* dropped) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        auto removed = workspace_.remove_variant(container, sound, drop_references);
        if (dropped) {
            *dropped = std::move(removed);
        }
        return id;
    });
}

std::optional<QString> Session::remove_unused_media(const wq::MediaLocation& copy) {
    return edit_structure([&] {
        if (!workspace_.remove_unused_media(copy.file, copy.id, copy.language)) {
            throw wwiser::Error(tx(Text::ChangesMediaStillUsed).toStdString());
        }
        return std::int64_t{0};
    });
}

void Session::revert(std::size_t change) {
    if (refuse_while_busy()) {
        return;
    }
    const auto& reverted = workspace_.changes().at(change);
    const bool structure = reverted.kind == wq::ChangeKind::Structure;
    const auto container = reverted.container;
    const bool property_edit = structure && wq::is_property_edit(reverted.structure);
    const auto previous = property_edit ? bank_roots() : BankRoots{};
    try {
        workspace_.revert(change);
    } catch (const std::exception& e) {
        log(wwiser::LogLevel::Error, qs(e.what()));
        if (property_edit && !std::ranges::equal(previous, workspace_.banks(), {}, {}, &wq::BankFile::root)) {
            finish_property_structure(previous);
        } else if (structure && !std::ranges::equal(previous, workspace_.banks(), {}, {}, &wq::BankFile::root)) {
            emit files_changed();
        }
        return;
    }
    if (property_edit) {
        finish_property_structure(previous);
        return;
    }
    if (structure) {
        emit files_changed();  // the bank as it was: its old tree
        emit focus(container);
        return;
    }
    emit content_changed();
}

void Session::revert_media(std::int64_t id) {
    if (refuse_while_busy()) {
        return;
    }
    try {
        workspace_.revert_media(id);
    } catch (const std::exception& e) {
        log(wwiser::LogLevel::Error, qs(e.what()));
        return;
    }
    emit content_changed();
}

void Session::undo() {
    if (refuse_while_busy()) {
        return;
    }
    const auto previous = bank_roots();
    try {
        finish_step(workspace_.undo(), previous);
    } catch (const std::exception& e) {
        log(wwiser::LogLevel::Error, qs(e.what()));
        emit files_changed();  // the history is gone, a bank may be parsed again
    }
}

void Session::redo() {
    if (refuse_while_busy()) {
        return;
    }
    const auto previous = bank_roots();
    try {
        finish_step(workspace_.redo(), previous);
    } catch (const std::exception& e) {
        log(wwiser::LogLevel::Error, qs(e.what()));
        emit files_changed();
    }
}

Session::BankRoots Session::bank_roots() const {
    BankRoots roots;
    roots.reserve(workspace_.banks().size());
    for (const auto& bank : workspace_.banks()) {
        roots.push_back(bank.root);
    }
    return roots;
}

void Session::finish_property_structure(const BankRoots& previous) {
    const BankReparse banks(previous, workspace_.banks());
    if (banks.compatible()) {
        emit property_structure_changed(banks);
    } else {
        emit files_changed();
    }
}

void Session::finish_step(const std::optional<wq::StepSummary>& step, const BankRoots& previous) {
    if (!step) {
        return;
    }
    if (!step->structure) {
        emit content_changed();
    } else if (step->property_structure) {
        finish_property_structure(previous);
    } else {
        emit files_changed();
        if (step->container != 0) {
            emit focus(step->container);
        }
    }
}

wq::SaveReport Session::save(const wq::SaveOptions& options) {
    if (refuse_while_busy()) {
        return {{}, {tx(Text::SessionTheFilesAreStillLoading).toStdString()}};
    }
    auto report = workspace_.save(options);
    emit content_changed();
    return report;
}

}  // namespace wq::gui
