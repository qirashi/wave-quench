#include "media_actions.h"

#include "extract_dialog.h"
#include "progress_window.h"
#include "qt_text.h"
#include "replace_folder_dialog.h"
#include "session.h"

#include "audio/batch_replace.h"
#include "audio/media_export.h"
#include "audio/replacement.h"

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
#include <QStringList>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <exception>
#include <stop_token>
#include <string>
#include <variant>

namespace wwgui::media_actions {
namespace {

const QString kWemFolder = QStringLiteral("wem");
const QString kExtractFolder = QStringLiteral("extract");

QString tr(const char* text) {
    return QCoreApplication::translate("MediaActions", text);
}

// "Звуки (*.wem *.wav ...)".
QString replacement_filter() {
    QStringList patterns{QStringLiteral("*.wem")};
    for (const auto extension : wwtools::audio::sound_extensions()) {
        patterns << QStringLiteral("*.") + QString::fromLatin1(extension.data(), static_cast<qsizetype>(extension.size()));
    }
    return tr("Звуки (%1);;Звук Wwise (*.wem);;Все файлы (*)").arg(patterns.join(QLatin1Char(' ')));
}

// Work on a worker under the modal progress window: the open files stay as
// they are while it reads them. `counter` has %1 done of %2; a single job
// has the gliding bar and `text`. An exception becomes the error text.
template <class Result, class Work>
Result run_with_progress(QWidget* parent, const QString& title, const QString& text, const QString& counter,
                         std::size_t total, Work work) {
    std::stop_source stop;
    ProgressWindow progress(title, total > 1 ? counter.arg(0).arg(total) : text, parent,
                            [&stop] { stop.request_stop(); });
    progress.set_progress(0, total > 1 ? static_cast<qint64>(total) : 0);
    progress.show();

    QFutureWatcher<Result> watcher;
    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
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
            return work(wwtools::audio::ConvertProgress(report), token);
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }));
    loop.exec();
    progress.finish();
    return watcher.result();
}

using ExportResult = std::variant<wwtools::audio::MediaExportReport, std::string>;

ExportResult run_export(QWidget* parent, const wwtools::Workspace& workspace,
                        std::span<const wwtools::audio::MediaJob> jobs,
                        const wwtools::audio::MediaExportOptions& options) {
    const QString counter = tr("Звуки: %1 из %2");
    return run_with_progress<ExportResult>(
        parent, tr("Извлечь звуки"), counter.arg(0).arg(jobs.size()), counter, jobs.size(),
        [&workspace, jobs, options](const wwtools::audio::ConvertProgress& progress, std::stop_token token) {
            return wwtools::audio::export_media(workspace, jobs, options, progress, token);
        });
}

void report_export(QWidget* parent, Session& session, const wwtools::audio::MediaExportReport& report,
                   const QString& folder) {
    for (const auto& failure : report.failures) {
        session.log(wwiser::LogLevel::Error, tr("%1.wem не извлечён: %2").arg(failure.id).arg(qs(failure.error)));
    }
    if (report.partial > 0) {
        session.log(wwiser::LogLevel::Warning,
                    tr("У %1 звуков только начало, что хранит банк: откройте их .pck").arg(report.partial));
    }
    if (report.missing > 0) {
        session.log(wwiser::LogLevel::Warning,
                    tr("%1 звуков не найдено: они в файлах, которые не открыты (.pck или .wem)").arg(report.missing));
    }
    const QString summary = tr("%1Извлечено %2 звуков в %3")
                                .arg(report.cancelled ? tr("Остановлено. ") : QString())
                                .arg(report.written)
                                .arg(QDir::toNativeSeparators(folder));
    session.log(wwiser::LogLevel::Info, summary);

    QMessageBox box(report.failures.empty() ? QMessageBox::Information : QMessageBox::Warning, tr("Извлечь звуки"),
                    summary + (report.failures.empty() && report.partial == 0 && report.missing == 0
                                   ? QString()
                                   : tr(".\nЧто не получилось — в логе.")),
                    QMessageBox::Ok, parent);
    QPushButton* open = box.addButton(tr("Открыть папку"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == open) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    }
}

void extract_sounds(QWidget* parent, Session& session, const std::vector<wwtools::audio::MediaJob>& jobs,
                    const QString& title) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tr("Подождите, файлы ещё загружаются"));
        return;
    }
    if (jobs.empty()) {
        QMessageBox::information(parent, tr("Извлечь звуки"), tr("Звуков нет: откройте банки, пакеты или .wem."));
        return;
    }
    const auto options = ask_extract_options(parent, title, jobs.size());
    if (!options) {
        return;
    }
    const ExportResult result = run_export(parent, session.workspace(), jobs, *options);
    if (const auto* error = std::get_if<std::string>(&result)) {
        session.log(wwiser::LogLevel::Error, tr("Извлечь звуки: %1").arg(qs(*error)));
        QMessageBox::warning(parent, tr("Извлечь звуки"), qs(*error));
        return;
    }
    report_export(parent, session, std::get<wwtools::audio::MediaExportReport>(result), qs(options->folder));
}

QString choose_folder(QWidget* parent, const QString& title, const QString& kind) {
    const QString folder = QFileDialog::getExistingDirectory(parent, title, last_folder(kind));
    if (!folder.isEmpty()) {
        remember_folder(kind, folder);
    }
    return folder;
}

// ---------------------------------------------------------------- replacing

using ReplaceJobs = std::vector<wwtools::audio::ReplaceJob>;
using PrepareResult = std::variant<wwtools::audio::PreparedReplacements, std::string>;

bool needs_encoding(const ReplaceJobs& jobs) {
    return std::ranges::any_of(jobs, [](const auto& job) { return !wwtools::audio::is_wem_file(job.file); });
}

// The new .wem: sounds are encoded on a worker under the progress window, a
// .wem is only read.
PrepareResult prepare(QWidget* parent, const wwtools::Workspace& workspace, const ReplaceJobs& jobs,
                      const QString& title) {
    const auto work = [&workspace, &jobs](const wwtools::audio::ConvertProgress& progress, std::stop_token token) {
        return wwtools::audio::prepare_replacements(workspace, jobs, progress, token);
    };
    if (!needs_encoding(jobs)) {
        try {
            return work({}, {});
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }
    const QString text = tr("Кодирование %1 как оригинал…").arg(qs(jobs.front().file.filename()));
    return run_with_progress<PrepareResult>(parent, title, text, tr("Кодирование: %1 из %2"), jobs.size(), work);
}

// A bank that keeps only the start of the .wem: what was replaced and where
// the whole sound is. Without an open .pck or .wem only the start plays.
void log_prefetch(Session& session, std::int64_t id, bool only_problems) {
    const auto& workspace = session.workspace();
    QStringList banks;
    QStringList streams;
    for (const auto& copy : workspace.locate_media(id)) {
        (copy.prefetch ? banks : streams) << qs(workspace.location_name(copy));
    }
    if (banks.isEmpty()) {
        return;
    }
    if (streams.isEmpty()) {
        session.log(wwiser::LogLevel::Warning,
                    tr("%1.wem: %2 хранит только начало звука, а потоковая копия не открыта: откройте .pck, "
                       "иначе в игре прозвучит только начало")
                        .arg(id)
                        .arg(banks.join(QStringLiteral(", "))));
    } else if (!only_problems) {
        session.log(wwiser::LogLevel::Info, tr("%1.wem: в %2 — начало нового звука той же длины, весь звук — в %3")
                                                .arg(id)
                                                .arg(banks.join(QStringLiteral(", ")), streams.join(QStringLiteral(", "))));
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
    auto& prepared = std::get<wwtools::audio::PreparedReplacements>(result);
    if (prepared.cancelled) {
        outcome.cancelled = true;
        session.log(wwiser::LogLevel::Warning, tr("%1: остановлено, ничего не заменено").arg(title));
        return outcome;
    }
    for (const auto& failure : prepared.failures) {
        fail(tr("%1 → %2.wem: %3").arg(qs(failure.file.filename())).arg(failure.id).arg(qs(failure.error)));
    }
    std::vector<std::int64_t> ids;
    for (const auto& replacement : prepared.ready) {
        ids.push_back(replacement.id);
    }
    std::vector<std::size_t> copies;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto error = session.replace_media(std::move(prepared.ready), &copies);
    QApplication::restoreOverrideCursor();
    if (error) {
        fail(*error);
    }
    for (std::size_t i = 0; i < copies.size(); ++i) {
        if (copies[i] == 0) {
            fail(tr("%1.wem нет в открытых файлах").arg(ids[i]));
            continue;
        }
        ++outcome.replaced;
        log_prefetch(session, ids[i], ids.size() > 1);
    }
    return outcome;
}

QString seconds_text(const QElapsedTimer& timer) {
    return QString::number(static_cast<double>(timer.elapsed()) / 1000.0, 'f', 1);
}

}  // namespace

void replace(QWidget* parent, Session& session, std::int64_t id, std::optional<std::uint32_t> language) {
    const QString file = QFileDialog::getOpenFileName(parent, tr("Заменить %1.wem").arg(id), last_folder(kWemFolder),
                                                      replacement_filter());
    if (!file.isEmpty()) {
        remember_folder(kWemFolder, file);
        replace_with(parent, session, id, file, language);
    }
}

void replace_with(QWidget* parent, Session& session, std::int64_t id, const QString& file,
                  std::optional<std::uint32_t> language) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tr("Подождите, файлы ещё загружаются"));
        return;
    }
    QElapsedTimer timer;
    timer.start();
    const ReplaceJobs jobs{{to_path(file), id, language}};
    const ReplaceOutcome outcome = replace_jobs(parent, session, jobs, tr("Замена %1.wem").arg(id));
    if (outcome.error) {
        QMessageBox::warning(parent, tr("Замена .wem"), *outcome.error);
    } else if (outcome.replaced > 0 && needs_encoding(jobs)) {
        session.log(wwiser::LogLevel::Info, tr("%1 закодирован в %2.wem как оригинал (%3 с)")
                                                .arg(QFileInfo(file).fileName())
                                                .arg(id)
                                                .arg(seconds_text(timer)));
    }
}

void replace_each(QWidget* parent, Session& session, std::span<const FileForWem> replacements, const QString& title) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tr("Подождите, файлы ещё загружаются"));
        return;
    }
    if (replacements.empty()) {
        return;
    }
    ReplaceJobs jobs;
    for (const auto& replacement : replacements) {
        jobs.push_back({to_path(replacement.file), replacement.id, std::nullopt});
    }
    QElapsedTimer timer;
    timer.start();
    const ReplaceOutcome outcome = replace_jobs(parent, session, jobs, title);
    if (outcome.cancelled) {
        return;
    }
    session.log(wwiser::LogLevel::Info,
                tr("%1: заменено .wem: %2 (%3 с)").arg(title).arg(outcome.replaced).arg(seconds_text(timer)));
    if (outcome.error) {
        QMessageBox::warning(parent, title, *outcome.error);
    }
}

QStringList choose_sounds(QWidget* parent, const QString& title) {
    const QStringList files = QFileDialog::getOpenFileNames(parent, title, last_folder(kWemFolder), replacement_filter());
    if (!files.isEmpty()) {
        remember_folder(kWemFolder, files.front());
    }
    return files;
}

std::vector<wwtools::MediaReplacement> encode_like(QWidget* parent, Session& session, std::int64_t like,
                                                   const QStringList& files, const QString& title) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tr("Подождите, файлы ещё загружаются"));
        return {};
    }
    ReplaceJobs jobs;
    for (const QString& file : files) {
        jobs.push_back({to_path(file), like, std::nullopt});
    }
    PrepareResult result = prepare(parent, session.workspace(), jobs, title);
    if (const auto* error = std::get_if<std::string>(&result)) {
        session.log(wwiser::LogLevel::Error, qs(*error));
        QMessageBox::warning(parent, title, qs(*error));
        return {};
    }
    auto& prepared = std::get<wwtools::audio::PreparedReplacements>(result);
    if (prepared.cancelled) {
        session.log(wwiser::LogLevel::Warning, tr("%1: остановлено").arg(title));
        return {};
    }
    QStringList errors;
    for (const auto& failure : prepared.failures) {
        errors << tr("%1: %2").arg(qs(failure.file.filename()), qs(failure.error));
        session.log(wwiser::LogLevel::Error, errors.back());
    }
    if (!errors.isEmpty()) {
        QMessageBox::warning(parent, title, errors.join(QLatin1Char('\n')));
    }
    return std::move(prepared.ready);
}

void replace_from_folder(QWidget* parent, Session& session) {
    const QString title = tr("Заменить звуки из папки");
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tr("Подождите, файлы ещё загружаются"));
        return;
    }
    if (session.workspace().empty()) {
        QMessageBox::information(parent, title, tr("Сначала откройте банки и пакеты, звуки которых меняете."));
        return;
    }
    const QString folder = choose_folder(parent, title, QStringLiteral("replace-folder"));
    if (folder.isEmpty()) {
        return;
    }
    std::vector<std::filesystem::path> files;
    try {
        files = wwtools::audio::replacement_files(to_path(folder), true);
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, title, qs(e.what()));
        return;
    }
    if (files.empty()) {
        QMessageBox::information(parent, title, tr("В папке и вложенных нет звуков: .wem, WAV, Ogg, FLAC, MP3…"));
        return;
    }
    const auto matches = confirm_folder_replacement(parent, session.workspace(), folder, files);
    if (!matches) {
        return;
    }
    ReplaceJobs jobs;
    for (const auto& match : *matches) {
        jobs.push_back({match.file, match.id, std::nullopt});
    }
    QElapsedTimer timer;
    timer.start();
    const ReplaceOutcome outcome = replace_jobs(parent, session, jobs, title);
    if (outcome.cancelled) {
        return;
    }
    const QString summary = tr("Заменено %1 .wem из %2 (%3 с)")
                                .arg(outcome.replaced)
                                .arg(QDir::toNativeSeparators(folder))
                                .arg(seconds_text(timer));
    session.log(wwiser::LogLevel::Info, summary);
    if (outcome.failed > 0) {
        QMessageBox::warning(parent, title, summary + tr(".\nНе получилось: %1, причины — в логе.").arg(outcome.failed));
    }
}

void revert(Session& session, std::int64_t id) {
    session.revert_media(id);
}

void extract(QWidget* parent, Session& session, std::int64_t id) {
    const auto& workspace = session.workspace();
    const auto copy = workspace.preferred_copy(id);
    if (!copy) {
        return;
    }
    const QString start = last_folder(kWemFolder) + QStringLiteral("/%1.wem").arg(id);
    const QString file = QFileDialog::getSaveFileName(parent, tr("Извлечь .wem"), start, tr("Звук Wwise (*.wem)"));
    if (file.isEmpty()) {
        return;
    }
    remember_folder(kWemFolder, file);
    try {
        if (!write_file(file, workspace.media_bytes(*copy))) {
            QMessageBox::warning(parent, tr("Извлечь .wem"), tr("Не удалось записать %1").arg(file));
            return;
        }
        session.log(copy->prefetch ? wwiser::LogLevel::Warning : wwiser::LogLevel::Info,
                    copy->prefetch ? tr("%1: в банке только начало звука, остальное в потоковом файле").arg(file)
                                   : tr("Извлечено: %1").arg(file));
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, tr("Извлечь .wem"), qs(e.what()));
    }
}

void extract_all(QWidget* parent, Session& session, std::span<const std::int64_t> ids, const QString& name) {
    extract_sounds(parent, session, wwtools::audio::id_media_jobs(ids), tr("Извлечь звуки: %1").arg(name));
}

void extract_banks(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks) {
    const auto jobs = wwtools::audio::bank_media_jobs(session.workspace(), banks);
    const QString title = banks.size() == 1 ? tr("Извлечь звуки банка %1").arg(qs(banks.front()->filename()))
                                            : tr("Извлечь звуки банков (%1)").arg(banks.size());
    extract_sounds(parent, session, jobs, title);
}

void extract_everything(QWidget* parent, Session& session) {
    extract_sounds(parent, session, wwtools::audio::all_media_jobs(session.workspace()), tr("Извлечь все звуки"));
}

void dump_xml(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks) {
    if (banks.empty()) {
        return;
    }
    const QString start = QDir(last_folder(kExtractFolder))
                              .filePath(banks.size() == 1 ? qs(banks.front()->filename()) + QStringLiteral(".xml")
                                                          : QStringLiteral("banks.xml"));
    const QString file = QFileDialog::getSaveFileName(parent, tr("Дамп XML"), start, tr("XML (*.xml)"));
    if (file.isEmpty()) {
        return;
    }
    remember_folder(kExtractFolder, file);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    try {
        wwiser::write_xml_file(banks, to_path(file));
        session.log(wwiser::LogLevel::Info, tr("Дамп записан: %1").arg(file));
    } catch (const std::exception& e) {
        session.log(wwiser::LogLevel::Error, qs(e.what()));
    }
    QApplication::restoreOverrideCursor();
}

void extract_package(QWidget* parent, Session& session, std::size_t package) {
    const QString folder = choose_folder(parent, tr("Извлечь всё из пакета"), QStringLiteral("package"));
    if (folder.isEmpty()) {
        return;
    }
    try {
        const auto count = session.workspace().packages().at(package).package->extract(to_path(folder));
        session.log(wwiser::LogLevel::Info, tr("Извлечено %1 файл(ов) в %2").arg(count).arg(folder));
    } catch (const std::exception& e) {
        QMessageBox::warning(parent, tr("Извлечь всё"), qs(e.what()));
    }
}

void extract_entries(QWidget* parent, Session& session, std::size_t package,
                     std::span<const wwiser::PackageEntry> entries) {
    if (entries.empty()) {
        return;
    }
    const QString folder = choose_folder(parent, tr("Извлечь записи"), QStringLiteral("package"));
    if (folder.isEmpty()) {
        return;
    }
    const auto& pck = *session.workspace().packages().at(package).package;
    int written = 0;
    for (const auto& entry : entries) {
        const QString path = QDir(folder).filePath(qs(pck.entry_path(entry)));
        QDir().mkpath(QFileInfo(path).absolutePath());
        if (write_file(path, pck.bytes(entry))) {
            ++written;
        } else {
            session.log(wwiser::LogLevel::Error, tr("Не удалось записать %1").arg(path));
        }
    }
    session.log(wwiser::LogLevel::Info, tr("Извлечено %1 файл(ов) в %2").arg(written).arg(folder));
}

}  // namespace wwgui::media_actions
