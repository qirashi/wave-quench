#include "media_actions.h"

#include "extract_dialog.h"
#include "gui_text.h"
#include "progress_window.h"
#include "qt_text.h"
#include "replace_folder_dialog.h"
#include "session.h"

#include "audio/batch_replace.h"
#include "audio/media_export.h"
#include "audio/replacement.h"
#include "core/linked_files.h"

#include <wwiser/xml_dumper.h>

#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <chrono>
#include <exception>
#include <map>
#include <memory>
#include <span>
#include <stop_token>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace wq::gui::media_actions {
namespace {

const QString kWemFolder = QStringLiteral("wem");
const QString kExtractFolder = QStringLiteral("extract");

QString audio_file_filter(std::string_view extension) {
    if (extension == wq::audio::extension(wq::audio::SoundFormat::Wem)) {
        return tx(Text::MediaWemSound);
    }
    const QString suffix = qs(extension);
    return QStringLiteral("%1 (*.%2)").arg(suffix.toUpper(), suffix);
}

QString replacement_filter() {
    const auto wem = wq::audio::extension(wq::audio::SoundFormat::Wem);
    QStringList patterns{QStringLiteral("*.") + qs(wem)};
    QStringList filters{audio_file_filter(wem)};
    for (const auto suffix : wq::audio::sound_extensions()) {
        patterns << QStringLiteral("*.") + qs(suffix);
        filters << audio_file_filter(suffix);
    }
    filters.prepend(tx(Text::MediaSoundFiles).arg(patterns.join(QLatin1Char(' '))));
    filters.append(tx(Text::ExplorerAllFiles) + QStringLiteral(" (*)"));
    return filters.join(QStringLiteral(";;"));
}

enum class SingleExport { Saved, WriteFailed, Cancelled };

bool save_sound(const QString& path, std::span<const std::uint8_t> data) {
    QSaveFile file(path);
    const auto size = static_cast<qint64>(data.size());
    return file.open(QIODevice::WriteOnly) && file.write(reinterpret_cast<const char*>(data.data()), size) == size &&
           file.commit();
}

// Work on a worker under the modal progress window: the open files stay as
// they are while it reads them. `counter` has %1 done of %2; a single job
// has the gliding bar and `text`. An exception becomes the error text.
// With `show_after`, work done sooner shows no window; until then the
// window takes no input either.
template <class Result, class Work>
Result run_with_progress(QWidget* parent, const QString& title, const QString& text, const QString& counter,
                         std::size_t total, Work work, std::chrono::milliseconds show_after = {}) {
    std::stop_source stop;
    ProgressWindow progress(title, total > 1 ? counter.arg(0).arg(total) : text, parent,
                            [&stop] { stop.request_stop(); });
    progress.set_progress(0, total > 1 ? static_cast<qint64>(total) : 0);

    QFutureWatcher<Result> watcher;
    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    QEventLoop wait;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &wait, &QEventLoop::quit);
    ProgressWindow* dialog = &progress;
    const auto report = [dialog, counter](std::size_t done, std::size_t all) {
        if (all < 2) {
            return;
        }
        QMetaObject::invokeMethod(
            dialog,
            [dialog, counter, done, all] {
                dialog->set_text(counter.arg(done).arg(all));
                dialog->set_progress(static_cast<qint64>(done), static_cast<qint64>(all));
            },
            Qt::QueuedConnection);
    };
    const std::stop_token token = stop.get_token();
    watcher.setFuture(QtConcurrent::run([work, report, token]() -> Result {
        try {
            return work(wq::audio::ConvertProgress(report), token);
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }));
    if (show_after.count() > 0) {
        QTimer::singleShot(show_after, &wait, &QEventLoop::quit);
        wait.exec(QEventLoop::ExcludeUserInputEvents);
    }
    if (!watcher.isFinished()) {
        progress.show();
        loop.exec();
    }
    progress.finish();
    return watcher.result();
}

using ExportResult = std::variant<wq::audio::MediaExportReport, std::string>;

ExportResult run_export(QWidget* parent, const wq::Workspace& workspace, std::span<const wq::audio::MediaJob> jobs,
                        const wq::audio::MediaExportOptions& options) {
    const QString counter = tx(Text::MediaSoundsProgress);
    return run_with_progress<ExportResult>(
        parent, tx(Text::MediaExtractSounds), counter.arg(0).arg(jobs.size()), counter, jobs.size(),
        [&workspace, jobs, options](const wq::audio::ConvertProgress& progress, std::stop_token token) {
            return wq::audio::export_media(workspace, jobs, options, progress, token);
        });
}

void report_export(QWidget* parent, Session& session, const wq::audio::MediaExportReport& report,
                   const QString& folder) {
    for (const auto& failure : report.failures) {
        session.log(wwiser::LogLevel::Error, tx(Text::MediaWemNotExtracted).arg(failure.id).arg(qs(failure.error)));
    }
    if (report.partial > 0) {
        session.log(wwiser::LogLevel::Warning, tx(Text::MediaSoundsHaveOnlyTheStartThe).arg(report.partial));
    }
    if (report.missing > 0) {
        session.log(wwiser::LogLevel::Warning, tx(Text::MediaSoundsNotFoundTheyAreIn).arg(report.missing));
    }
    const QString summary = tx(Text::MediaExtractedSoundsTo)
                                .arg(report.cancelled ? tx(Text::CommonStopped) : QString())
                                .arg(report.written)
                                .arg(QDir::toNativeSeparators(folder));
    session.log(wwiser::LogLevel::Info, summary);

    QMessageBox box(report.failures.empty() ? QMessageBox::Information : QMessageBox::Warning,
                    tx(Text::MediaExtractSounds),
                    summary + (report.failures.empty() && report.partial == 0 && report.missing == 0
                                   ? QString()
                                   : tx(Text::MediaWhatFailedIsInTheLog)),
                    QMessageBox::Ok, parent);
    QPushButton* open = box.addButton(tx(Text::CommonOpenFolder), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == open) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    }
}

void extract_sounds(QWidget* parent, Session& session, const std::vector<wq::audio::MediaJob>& jobs,
                    const QString& title) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
        return;
    }
    if (jobs.empty()) {
        QMessageBox::information(parent, tx(Text::MediaExtractSounds), tx(Text::MediaNoSoundsOpenBanksPackagesOr));
        return;
    }
    const auto options = ask_extract_options(parent, title, jobs.size());
    if (!options) {
        return;
    }
    const ExportResult result = run_export(parent, session.workspace(), jobs, *options);
    if (const auto* error = std::get_if<std::string>(&result)) {
        session.log(wwiser::LogLevel::Error, tx(Text::MediaExtractSoundsOf).arg(qs(*error)));
        QMessageBox::warning(parent, tx(Text::MediaExtractSounds), qs(*error));
        return;
    }
    report_export(parent, session, std::get<wq::audio::MediaExportReport>(result), qs(options->folder));
}

QString choose_folder(QWidget* parent, const QString& title, const QString& kind) {
    const QString folder = QFileDialog::getExistingDirectory(parent, title, last_folder(kind));
    if (!folder.isEmpty()) {
        remember_folder(kind, folder);
    }
    return folder;
}

// ---------------------------------------------------------------- replacing

using ReplaceJobs = std::vector<wq::audio::ReplaceJob>;
using PrepareResult = std::variant<wq::audio::PreparedReplacements, std::string>;

bool needs_encoding(const ReplaceJobs& jobs) {
    return std::ranges::any_of(jobs, [](const auto& job) { return !wq::audio::is_wem_file(job.file); });
}

// The new .wem: sounds are encoded on a worker under the progress window, a
// .wem is only read.
PrepareResult prepare(QWidget* parent, const wq::Workspace& workspace, const ReplaceJobs& jobs, const QString& title) {
    const auto work = [&workspace, &jobs](const wq::audio::ConvertProgress& progress, std::stop_token token) {
        return wq::audio::prepare_replacements(workspace, jobs, progress, token);
    };
    if (!needs_encoding(jobs)) {
        try {
            return work({}, {});
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }
    const QString text = tx(Text::MediaEncodingLikeTheOriginal).arg(qs(jobs.front().file.filename()));
    return run_with_progress<PrepareResult>(parent, title, text, tx(Text::MediaEncodingOf), jobs.size(), work);
}

// A bank that keeps only the start of the .wem: what was replaced and where
// the whole sound is. Without an open .pck or .wem only the start plays.
void log_prefetch(Session& session, std::int64_t id, const wq::ReplaceScope& scope, bool only_problems) {
    const auto& workspace = session.workspace();
    QStringList banks;
    QStringList streams;
    for (const auto& copy : workspace.copies_to_replace(id, scope)) {
        (copy.prefetch ? banks : streams) << qs(workspace.location_name(copy));
    }
    if (banks.isEmpty()) {
        return;
    }
    if (streams.isEmpty()) {
        session.log(wwiser::LogLevel::Warning,
                    tx(Text::MediaWemHoldsOnlyTheStartOf).arg(id).arg(banks.join(QStringLiteral(", "))));
    } else if (!only_problems) {
        session.log(wwiser::LogLevel::Info,
                    tx(Text::MediaWemHasTheStartOfThe)
                        .arg(id)
                        .arg(banks.join(QStringLiteral(", ")), streams.join(QStringLiteral(", "))));
    }
}

using SharingResult = std::variant<std::shared_ptr<wq::LoadBatch>, std::string>;

// The banks next to the open ones that have the .wem of `ids` too
// (wq::load_sharing_banks), opened if the user wants them replaced as well.
// The window of the search shows only if it takes long.
void offer_other_banks(QWidget* parent, Session& session, std::span<const std::int64_t> ids, const QString& title) {
    if (ids.empty()) {
        return;
    }
    const auto& workspace = session.workspace();
    const auto logger = session.thread_logger();
    const std::vector<std::int64_t> wanted(ids.begin(), ids.end());
    constexpr std::chrono::milliseconds kShowAfter{300};
    const SharingResult result = run_with_progress<SharingResult>(
        parent, title, tx(Text::MediaLookingForOtherBanks), QString(), 1,
        [&workspace, wanted, logger](const wq::audio::ConvertProgress&, std::stop_token token) -> SharingResult {
            return std::make_shared<wq::LoadBatch>(wq::load_sharing_banks(workspace, wanted, logger, token));
        },
        kShowAfter);
    if (const auto* error = std::get_if<std::string>(&result)) {
        session.log(wwiser::LogLevel::Warning, tx(Text::MediaOtherBanksNotSearched).arg(qs(*error)));
        return;
    }
    const auto& batch = std::get<std::shared_ptr<wq::LoadBatch>>(result);
    if (batch->banks.empty()) {
        return;
    }
    constexpr std::size_t kNamed = 10;
    QStringList names;
    for (std::size_t i = 0; i < batch->banks.size() && i < kNamed; ++i) {
        names << qs(batch->banks[i].input.file.filename());
    }
    if (batch->banks.size() > kNamed) {
        names << QStringLiteral("…");
    }
    QMessageBox box(QMessageBox::Question, title,
                    tx(Text::MediaOtherBanksHaveTheWem).arg(batch->banks.size()).arg(names.join(QLatin1Char('\n'))),
                    QMessageBox::NoButton, parent);
    QPushButton* open = box.addButton(tx(Text::MediaOpenAndReplaceThere), QMessageBox::AcceptRole);
    box.addButton(tx(Text::MediaOnlyInTheOpenFiles), QMessageBox::RejectRole);
    box.setDefaultButton(open);
    box.exec();
    if (box.clickedButton() == open) {
        session.add_banks(std::move(*batch));
    }
}

struct ReplaceOutcome {
    std::size_t replaced = 0;  // .wem
    std::size_t failed = 0;
    bool cancelled = false;
    std::optional<QString> error;  // the first one
};

// Encodes the sounds and gives the new .wem to the session; failures go to
// the log. Stopped, it replaces nothing.
ReplaceOutcome replace_jobs(QWidget* parent, Session& session, const ReplaceJobs& jobs, const QString& title) {
    ReplaceOutcome outcome;
    const auto fail = [&](const QString& error) {
        session.log(wwiser::LogLevel::Error, error);
        ++outcome.failed;
        if (!outcome.error) {
            outcome.error = error;
        }
    };
    PrepareResult result = prepare(parent, session.workspace(), jobs, title);
    if (const auto* error = std::get_if<std::string>(&result)) {
        fail(qs(*error));
        return outcome;
    }
    auto& prepared = std::get<wq::audio::PreparedReplacements>(result);
    if (prepared.cancelled) {
        outcome.cancelled = true;
        session.log(wwiser::LogLevel::Warning, tx(Text::MediaStoppedNothingReplaced).arg(title));
        return outcome;
    }
    for (const auto& failure : prepared.failures) {
        fail(tx(Text::MediaReplacedLine).arg(qs(failure.file.filename())).arg(failure.id).arg(qs(failure.error)));
    }
    std::vector<std::pair<std::int64_t, wq::ReplaceScope>> ids;
    std::vector<std::int64_t> media;
    for (const auto& replacement : prepared.ready) {
        ids.emplace_back(replacement.id, replacement.scope);
        media.push_back(replacement.id);
    }
    offer_other_banks(parent, session, media, title);
    std::vector<std::size_t> copies;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto error = session.replace_media(std::move(prepared.ready), &copies);
    QApplication::restoreOverrideCursor();
    if (error) {
        fail(*error);
    }
    for (std::size_t i = 0; i < copies.size(); ++i) {
        if (copies[i] == 0) {
            fail(tx(Text::MediaWemIsNotInTheOpen).arg(ids[i].first));
            continue;
        }
        ++outcome.replaced;
        log_prefetch(session, ids[i].first, ids[i].second, ids.size() > 1);
    }
    return outcome;
}

QString seconds_text(const QElapsedTimer& timer) {
    return QString::number(static_cast<double>(timer.elapsed()) / 1000.0, 'f', 1);
}

}  // namespace

wq::ReplaceScope shown_in(const Session& session, const wwiser::Root* bank) {
    const auto language = bank ? session.workspace().bank_language(*bank) : 0;
    return {std::nullopt, language != 0 ? std::optional(language) : std::nullopt};
}

QString language_note(const Session& session, std::int64_t id, const wq::ReplaceScope& scope) {
    const auto& workspace = session.workspace();
    QStringList names;
    for (const auto& copy : workspace.copies_to_replace(id, scope)) {
        const QString name = qs(workspace.voice_language_name(workspace.copy_language(copy)));
        if (!name.isEmpty() && !names.contains(name)) {
            names << name;
        }
    }
    return names.isEmpty() ? QString() : tx(Text::PropsBankLanguage).arg(names.join(QStringLiteral(", ")));
}

void replace(QWidget* parent, Session& session, std::int64_t id, const wq::ReplaceScope& scope) {
    const QString title = tx(Text::CommonReplaceWemId).arg(id) + language_note(session, id, scope);
    const QString file = QFileDialog::getOpenFileName(parent, title, last_folder(kWemFolder), replacement_filter());
    if (!file.isEmpty()) {
        remember_folder(kWemFolder, file);
        replace_with(parent, session, id, file, scope);
    }
}

void replace_with(QWidget* parent, Session& session, std::int64_t id, const QString& file,
                  const wq::ReplaceScope& scope) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
        return;
    }
    QElapsedTimer timer;
    timer.start();
    const ReplaceJobs jobs{{to_path(file), id, scope}};
    const ReplaceOutcome outcome = replace_jobs(parent, session, jobs, tx(Text::MediaReplacingWemId).arg(id));
    if (outcome.error) {
        QMessageBox::warning(parent, tx(Text::MediaReplacingWem), *outcome.error);
    } else if (outcome.replaced > 0 && needs_encoding(jobs)) {
        session.log(wwiser::LogLevel::Info, tx(Text::MediaEncodedIntoWemLikeTheOriginal)
                                                .arg(QFileInfo(file).fileName())
                                                .arg(id)
                                                .arg(seconds_text(timer)));
    }
}

void replace_each(QWidget* parent, Session& session, std::span<const FileForWem> replacements, const QString& title,
                  const wq::ReplaceScope& scope) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
        return;
    }
    if (replacements.empty()) {
        return;
    }
    ReplaceJobs jobs;
    for (const auto& replacement : replacements) {
        jobs.push_back({to_path(replacement.file), replacement.id, scope});
    }
    QElapsedTimer timer;
    timer.start();
    const ReplaceOutcome outcome = replace_jobs(parent, session, jobs, title);
    if (outcome.cancelled) {
        return;
    }
    session.log(wwiser::LogLevel::Info,
                tx(Text::MediaWemReplacedS).arg(title).arg(outcome.replaced).arg(seconds_text(timer)));
    if (outcome.error) {
        QMessageBox::warning(parent, title, *outcome.error);
    }
}

QStringList choose_sounds(QWidget* parent, const QString& title) {
    const QStringList files =
        QFileDialog::getOpenFileNames(parent, title, last_folder(kWemFolder), replacement_filter());
    if (!files.isEmpty()) {
        remember_folder(kWemFolder, files.front());
    }
    return files;
}

std::vector<wq::MediaReplacement> encode_like(QWidget* parent, Session& session, std::int64_t like,
                                              const QStringList& files, const QString& title,
                                              const wq::ReplaceScope& scope) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
        return {};
    }
    ReplaceJobs jobs;
    for (const QString& file : files) {
        jobs.push_back({to_path(file), like, scope});
    }
    PrepareResult result = prepare(parent, session.workspace(), jobs, title);
    if (const auto* error = std::get_if<std::string>(&result)) {
        session.log(wwiser::LogLevel::Error, qs(*error));
        QMessageBox::warning(parent, title, qs(*error));
        return {};
    }
    auto& prepared = std::get<wq::audio::PreparedReplacements>(result);
    if (prepared.cancelled) {
        session.log(wwiser::LogLevel::Warning, tx(Text::MediaStopped).arg(title));
        return {};
    }
    QStringList errors;
    for (const auto& failure : prepared.failures) {
        errors << QStringLiteral("%1: %2").arg(qs(failure.file.filename()), qs(failure.error));
        session.log(wwiser::LogLevel::Error, errors.back());
    }
    if (!errors.isEmpty()) {
        QMessageBox::warning(parent, title, errors.join(QLatin1Char('\n')));
    }
    return std::move(prepared.ready);
}

void replace_from_folder(QWidget* parent, Session& session) {
    const QString title = tx(Text::CommonBatchReplace);
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
        return;
    }
    if (session.workspace().empty()) {
        QMessageBox::information(parent, title, tx(Text::MediaFirstOpenTheBanksAndPackages));
        return;
    }
    const QString folder = choose_folder(parent, tx(Text::MediaBatchReplaceFolder), QStringLiteral("replace-folder"));
    if (folder.isEmpty()) {
        return;
    }
    std::vector<std::filesystem::path> files;
    try {
        files = wq::audio::replacement_files(to_path(folder), true);
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, title, qs(e.what()));
        return;
    }
    if (files.empty()) {
        QMessageBox::information(parent, title, tx(Text::MediaNoSoundsInTheFolderAnd));
        return;
    }
    const auto matches = confirm_folder_replacement(parent, session.workspace(), folder, files);
    if (!matches) {
        return;
    }
    ReplaceJobs jobs;
    for (const auto& match : *matches) {
        jobs.push_back({match.file, match.id, {}});
    }
    QElapsedTimer timer;
    timer.start();
    const ReplaceOutcome outcome = replace_jobs(parent, session, jobs, title);
    if (outcome.cancelled) {
        return;
    }
    const QString summary = tx(Text::MediaReplacedWemOfS)
                                .arg(outcome.replaced)
                                .arg(QDir::toNativeSeparators(folder))
                                .arg(seconds_text(timer));
    session.log(wwiser::LogLevel::Info, summary);
    if (outcome.failed > 0) {
        QMessageBox::warning(parent, title, summary + tx(Text::MediaFailedTheReasonsAreInThe).arg(outcome.failed));
    }
}

void revert(Session& session, std::int64_t id) {
    session.revert_media(id);
}

void extract(QWidget* parent, Session& session, std::int64_t id) {
    if (const auto copy = session.workspace().preferred_copy(id)) {
        extract(parent, session, *copy);
    }
}

void extract(QWidget* parent, Session& session, const wq::MediaLocation& copy) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
        return;
    }
    const auto& workspace = session.workspace();
    const auto id = copy.id;
    using wq::audio::SoundFormat;
    const QString title = tx(Text::MediaExtractSound);
    QString selected = audio_file_filter(wq::audio::extension(SoundFormat::Wem));
    QStringList filters{selected};
    std::map<QString, SoundFormat> formats{{selected, SoundFormat::Wem}};
    for (const auto& [format, suffix] : wq::audio::kSoundFormats) {
        if (format != SoundFormat::Wem) {
            const QString filter = audio_file_filter(suffix);
            filters.append(filter);
            formats.emplace(filter, format);
        }
    }
    const QString name = QStringLiteral("%1.wem").arg(id);
    const QString start = QDir(last_folder(kWemFolder)).filePath(name);
    QString file = QFileDialog::getSaveFileName(parent, title, start, filters.join(QStringLiteral(";;")), &selected);
    if (file.isEmpty()) {
        return;
    }
    const auto format = formats.at(selected);
    const auto extension = wq::audio::extension(format);
    if (QFileInfo(file).suffix().compare(qs(extension), Qt::CaseInsensitive) != 0) {
        file = qs(to_path(file).replace_extension(extension));
        if (QFileInfo::exists(file) &&
            QMessageBox::question(parent, title, tx(Text::MediaReplaceFile).arg(file),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
            return;
        }
    }
    remember_folder(kWemFolder, file);
    using Result = std::variant<SingleExport, std::string>;
    const auto result = run_with_progress<Result>(
        parent, title, tx(Text::MediaExportingSound).arg(id), {}, 1,
        [&workspace, copy, format, file](const wq::audio::ConvertProgress&, std::stop_token stop) -> Result {
            auto bytes = workspace.media_bytes(copy);
            if (format != SoundFormat::Wem) {
                wq::audio::EncodeSettings settings;
                settings.format = format;
                bytes = wq::audio::transcode_media(std::move(bytes), copy.id, settings);
            }
            if (stop.stop_requested()) {
                return SingleExport::Cancelled;
            }
            return save_sound(file, bytes) ? SingleExport::Saved : SingleExport::WriteFailed;
        },
        std::chrono::milliseconds(200));
    if (const auto* error = std::get_if<std::string>(&result)) {
        QMessageBox::warning(parent, title, qs(*error));
        return;
    }
    const auto status = std::get<SingleExport>(result);
    if (status == SingleExport::WriteFailed) {
        QMessageBox::warning(parent, title, tx(Text::MediaCouldntWrite).arg(file));
    } else if (status == SingleExport::Saved) {
        session.log(
            copy.prefetch ? wwiser::LogLevel::Warning : wwiser::LogLevel::Info,
            copy.prefetch ? tx(Text::MediaOnlyTheStartOfTheSound).arg(file) : tx(Text::MediaExtracted).arg(file));
    }
}

void extract_all(QWidget* parent, Session& session, std::span<const std::int64_t> ids, const QString& name) {
    extract_sounds(parent, session, wq::audio::id_media_jobs(ids), tx(Text::MediaExtractSoundsOf).arg(name));
}

void extract_banks(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks) {
    const auto jobs = wq::audio::bank_media_jobs(session.workspace(), banks);
    const QString title = banks.size() == 1 ? tx(Text::MediaExtractTheSoundsOfBank).arg(qs(banks.front()->filename()))
                                            : tx(Text::MediaExtractTheSoundsOfBanks).arg(banks.size());
    extract_sounds(parent, session, jobs, title);
}

void extract_everything(QWidget* parent, Session& session) {
    extract_sounds(parent, session, wq::audio::all_media_jobs(session.workspace()), tx(Text::MediaExtractAllSounds));
}

void export_xorpad(QWidget* parent, Session& session) {
    const auto key = session.workspace().bank_options().xorpad;
    if (session.busy() || !key || key->empty()) {
        return;
    }
    const auto title = tx(Text::MediaExportXorpadTitle);
    const auto folder = choose_folder(parent, title, kExtractFolder);
    if (folder.isEmpty()) {
        return;
    }
    const auto path = QDir(folder).filePath(QStringLiteral("xorpad.bin"));
    if (QFileInfo::exists(path) &&
        QMessageBox::question(parent, title, tx(Text::MediaReplaceFile).arg(path), QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    QSaveFile file(path);
    const auto size = static_cast<qint64>(key->size());
    if (!file.open(QIODevice::WriteOnly) || file.write(reinterpret_cast<const char*>(key->data()), size) != size ||
        !file.commit()) {
        QMessageBox::warning(parent, title, tx(Text::MediaCouldntWrite).arg(path));
        return;
    }
    session.log(wwiser::LogLevel::Info, tx(Text::MediaXorpadExported).arg(path));
}

void dump_xml(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks) {
    if (banks.empty()) {
        return;
    }
    const QString start = QDir(last_folder(kExtractFolder))
                              .filePath(banks.size() == 1 ? qs(banks.front()->filename()) + QStringLiteral(".xml")
                                                          : QStringLiteral("banks.xml"));
    const QString file = QFileDialog::getSaveFileName(parent, tx(Text::MediaXMLDump), start, tx(Text::MediaXMLXml));
    if (file.isEmpty()) {
        return;
    }
    remember_folder(kExtractFolder, file);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        wwiser::write_xml_file(banks, to_path(file));
        session.log(wwiser::LogLevel::Info, tx(Text::MediaDumpWritten).arg(file));
    } catch (const std::exception& e) {
        session.log(wwiser::LogLevel::Error, qs(e.what()));
    }
    QApplication::restoreOverrideCursor();
}

void extract_package(QWidget* parent, Session& session, std::size_t package) {
    const QString folder = choose_folder(parent, tx(Text::MediaExtractAllFromThePackage), QStringLiteral("package"));
    if (folder.isEmpty()) {
        return;
    }
    try {
        const auto count = session.workspace().packages().at(package).package->extract(to_path(folder));
        session.log(wwiser::LogLevel::Info, tx(Text::MediaExtractedFileSTo).arg(count).arg(folder));
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, tx(Text::MediaExtractAll), qs(e.what()));
    }
}

void extract_entries(QWidget* parent, Session& session, std::size_t package,
                     std::span<const wwiser::PackageEntry> entries) {
    if (entries.empty()) {
        return;
    }
    const auto& pck = *session.workspace().packages().at(package).package;
    if (std::ranges::all_of(entries, [](const auto& entry) { return entry.table == wwiser::PackageTable::Sounds; })) {
        std::vector<wq::audio::MediaJob> jobs;
        jobs.reserve(entries.size());
        for (const auto& entry : entries) {
            const auto id = static_cast<std::int64_t>(entry.id);
            const wq::MediaLocation copy{
                {wq::FileKind::Package, package}, id, entry.language_id, static_cast<std::size_t>(entry.size)};
            jobs.push_back({pck.entry_path(entry).parent_path(), id, copy});
        }
        if (jobs.size() == 1) {
            extract(parent, session, *jobs.front().location);
        } else {
            extract_sounds(parent, session, jobs, tx(Text::MediaExtractSounds));
        }
        return;
    }
    const QString folder = choose_folder(parent, tx(Text::MediaExtractEntries), QStringLiteral("package"));
    if (folder.isEmpty()) {
        return;
    }
    int written = 0;
    for (const auto& entry : entries) {
        const QString path = QDir(folder).filePath(qs(pck.entry_path(entry)));
        QDir().mkpath(QFileInfo(path).absolutePath());
        if (write_file(path, pck.bytes(entry))) {
            ++written;
        } else {
            session.log(wwiser::LogLevel::Error, tx(Text::MediaCouldntWrite).arg(path));
        }
    }
    session.log(wwiser::LogLevel::Info, tx(Text::MediaExtractedFileSTo).arg(written).arg(folder));
}

}  // namespace wq::gui::media_actions
