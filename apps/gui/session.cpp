#include "session.h"

#include "gui_text.h"
#include "name_base_store.h"
#include "qt_text.h"

#include "core/name_bases.h"

#include <wwiser/hierarchy.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QMetaObject>
#include <QPointer>
#include <QtConcurrent/QtConcurrentRun>

#include <exception>
#include <vector>

namespace wq::gui {

// What the worker produces: the new files and names for all banks.
struct LoadJob {
    wq::LoadBatch batch;
    std::shared_ptr<wwiser::Names> names;
    wq::NameCoverage coverage;
    std::shared_ptr<const wwiser::NameDb> name_db;
    std::unordered_set<std::uint32_t> hashed_ids;
    bool names_only = false;  // no files: the names again, with other bases
};

namespace {

std::filesystem::path program_folder() {
    return to_path(QCoreApplication::applicationDirPath());
}

}  // namespace

Session::Session(QObject* parent) : QObject(parent), workspace_(thread_logger()) {}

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
            self.data(), [self, level, message = qs(text)] {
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
    log(wwiser::LogLevel::Info, tx(Text::SessionOpeningBanksFromPackage).arg(qs(workspace_.file_name({wq::FileKind::Package, package}))));
    start_job({}, std::move(inputs));
}

void Session::start_load(const QStringList& paths) {
    std::vector<std::filesystem::path> files;
    for (const QString& path : paths) {
        files.push_back(to_path(QDir::fromNativeSeparators(path)));
    }
    auto inputs = wq::collect_inputs(files);
    if (inputs.empty()) {
        log(wwiser::LogLevel::Warning, tx(Text::SessionNoBnkPckOrWemFiles));
        return;
    }
    log(wwiser::LogLevel::Info, tx(Text::SessionLoadingFiles).arg(inputs.size()));
    start_job(std::move(inputs));
}

void Session::reload_names() {
    if (busy()) {
        names_queued_ = true;
        return;
    }
    if (workspace_.roots().empty()) {
        return;
    }
    start_job({});
}

void Session::start_job(std::vector<wq::InputFile> inputs, std::vector<wq::PackedBankInput> packed) {
    names_queued_ = false;
    const auto existing = workspace_.roots();
    const auto package_folders = workspace_.package_folders();
    const auto logger = thread_logger();
    const auto name_db = name_db_;
    const bool load_db = !name_db_loaded_;
    name_db_loaded_ = true;

    watcher_ = std::make_unique<QFutureWatcher<std::shared_ptr<LoadJob>>>();
    connect(watcher_.get(), &QFutureWatcherBase::finished, this, &Session::finish_load);
    auto bases = enabled_base_files();
    watcher_->setFuture(QtConcurrent::run([inputs = std::move(inputs), packed = std::move(packed), existing,
                                           package_folders, logger, name_db, load_db, bases = std::move(bases)] {
        auto job = std::make_shared<LoadJob>();
        job->names_only = inputs.empty() && packed.empty();
        job->batch = wq::load_inputs(inputs, logger);
        auto from_packages = wq::load_packed_banks(packed, logger);
        for (auto& bank : from_packages.banks) {
            job->batch.banks.push_back(std::move(bank));
        }
        job->batch.failed += from_packages.failed;
        job->name_db = load_db ? wq::load_name_db(program_folder() / "wwnames.db3", logger) : name_db;

        std::vector<const wwiser::Root*> banks = existing;
        for (const auto& bank : job->batch.banks) {
            banks.push_back(bank.root.get());
        }
        wq::NameSources sources;
        sources.lists.push_back(program_folder() / "wwnames.txt");
        sources.database = job->name_db;
        sources.bases = bases;
        sources.package_folders = package_folders;
        for (const auto& package : job->batch.packages) {
            sources.package_folders.push_back(package.input.file.parent_path());
        }
        job->names = wq::load_names(banks, sources, logger);
        job->coverage = wq::name_coverage(banks, *job->names);
        job->hashed_ids = wq::hashed_ids(banks);
        return job;
    }));
    emit busy_changed(true);
}

void Session::finish_load() {
    const auto job = watcher_->result();
    watcher_.reset();
    name_db_ = job->name_db;
    hashed_ids_ = std::move(job->hashed_ids);
    if (job->names_only) {
        workspace_.set_names(job->names, job->coverage);
        log(wwiser::LogLevel::Info,
            tx(Text::SessionNamesUpdatedOfObjectsHaveA).arg(job->coverage.named).arg(job->coverage.total));
        emit files_changed();
        start_queued();
        return;
    }
    const auto banks = job->batch.banks.size();
    const auto packages = job->batch.packages.size();
    const auto media = job->batch.media.size();
    const auto failed = job->batch.failed;
    workspace_.add(std::move(job->batch));
    workspace_.set_names(job->names, job->coverage);

    QString summary = tx(Text::SessionLoadedBanksPackagesWem).arg(banks).arg(packages).arg(media);
    if (failed != 0) {
        summary += tx(Text::SessionWithErrors).arg(failed);
    }
    log(failed != 0 ? wwiser::LogLevel::Warning : wwiser::LogLevel::Info, summary);
    emit files_changed();
    start_queued();
}

// A load picks the bases that are on when it starts: a reload of the names
// waits only if no load follows.
void Session::start_queued() {
    if (!queued_.isEmpty()) {
        start_load(std::exchange(queued_, {}));
    }
    if (!busy() && names_queued_) {
        reload_names();
    }
    if (!busy()) {
        emit busy_changed(false);
    }
}

void Session::close_all() {
    if (refuse_while_busy()) {
        return;
    }
    workspace_.clear();
    hashed_ids_.clear();
    emit files_changed();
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
    hashed_ids_ = wq::hashed_ids(workspace_.roots());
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

std::optional<QString> Session::set_field(wwiser::Field& field, wwiser::FieldValue value) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    try {
        workspace_.set_field(field, std::move(value));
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
std::optional<QString> Session::edit_structure(Edit edit) {
    if (refuse_while_busy()) {
        return tx(Text::SessionTheFilesAreStillLoading);
    }
    std::int64_t focus_id = 0;
    try {
        focus_id = edit();
    } catch (const std::exception& e) {
        const QString error = qs(e.what());
        log(wwiser::LogLevel::Error, error);
        return error;
    }
    emit files_changed();
    emit focus(focus_id);
    return std::nullopt;
}

std::optional<QString> Session::add_variant(const wwiser::Object& container, const wwiser::Object& like,
                                            wq::MediaReplacement wem,
                                            const wq::Workspace::VariantOptions& options) {
    return edit_structure(
        [&] { return workspace_.add_variant(container, like, std::move(wem.data), wem.source, options); });
}

std::optional<QString> Session::remove_variant(const wwiser::Object& container, const wwiser::Object& sound,
                                               bool drop_references,
                                               std::vector<wwiser::DroppedReference>* dropped) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    return edit_structure([&] {
        auto removed = workspace_.remove_variant(container, sound, drop_references);
        if (dropped) {
            *dropped = std::move(removed);
        }
        return id;
    });
}

void Session::revert(std::size_t change) {
    if (refuse_while_busy()) {
        return;
    }
    const auto& reverted = workspace_.changes().at(change);
    const bool structure = reverted.kind == wq::ChangeKind::Structure;
    const auto container = reverted.container;
    try {
        workspace_.revert(change);
    } catch (const std::exception& e) {
        log(wwiser::LogLevel::Error, qs(e.what()));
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
    }
    emit content_changed();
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
