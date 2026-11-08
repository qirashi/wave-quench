#include "media_actions.hpp"

#include "extract_dialog.hpp"
#include "qt_text.hpp"
#include "session.hpp"

#include "audio/media_export.hpp"
#include "audio/replacement.hpp"

#include <wwiser/xml_dumper.hpp>

#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QProgressDialog>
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

using ExportResult = std::variant<wwtools::audio::MediaExportReport, std::string>;

// The work in the background under a modal progress window: the open files
// stay as they are while it reads them.
ExportResult run_export(QWidget* parent, const wwtools::Workspace& workspace,
                        std::span<const wwtools::audio::MediaJob> jobs,
                        const wwtools::audio::MediaExportOptions& options) {
    QProgressDialog progress(tr("Извлечение звуков…"), tr("Остановить"), 0, static_cast<int>(jobs.size()), parent);
    progress.setWindowTitle(tr("Извлечь звуки"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    std::stop_source stop;
    // Cancelling hides the window; it comes back until the files in work are written.
    QObject::connect(&progress, &QProgressDialog::canceled, &progress, [&progress, &stop] {
        stop.request_stop();
        progress.setLabelText(tr("Останавливается…"));
        progress.show();
    });
    progress.show();

    QFutureWatcher<ExportResult> watcher;
    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    QProgressDialog* dialog = &progress;
    const std::stop_token token = stop.get_token();
    watcher.setFuture(QtConcurrent::run([&workspace, jobs, options, dialog, token]() -> ExportResult {
        try {
            return wwtools::audio::export_media(
                workspace, jobs, options,
                [dialog](std::size_t done, std::size_t) {
                    QMetaObject::invokeMethod(
                        dialog, [dialog, done] { dialog->setValue(static_cast<int>(done)); }, Qt::QueuedConnection);
                },
                token);
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }));
    loop.exec();
    progress.close();
    return watcher.result();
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
    const bool encode = !file.endsWith(QStringLiteral(".wem"), Qt::CaseInsensitive);
    QElapsedTimer timer;
    timer.start();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const auto error = session.replace_media(id, file, language);
    QApplication::restoreOverrideCursor();
    if (error) {
        QMessageBox::warning(parent, tr("Замена .wem"), *error);
    } else if (encode) {
        session.log(wwiser::LogLevel::Info, tr("%1 закодирован в %2.wem как оригинал (%3 с)")
                                                .arg(QFileInfo(file).fileName())
                                                .arg(id)
                                                .arg(static_cast<double>(timer.elapsed()) / 1000.0, 0, 'f', 1));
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
