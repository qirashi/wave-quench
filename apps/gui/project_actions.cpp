#include "project_actions.h"

#include "gui_text.h"
#include "progress_window.h"
#include "qt_text.h"
#include "session.h"

#include "project/project_export.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QXmlStreamReader>
#include <QtConcurrent/QtConcurrentRun>

#include <atomic>
#include <exception>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <variant>

namespace wq::gui::project_actions {
namespace {

const QString kProjectFolder = QStringLiteral("project");

using ExportResult = std::variant<wq::project::ProjectExportReport, std::string>;
using wq::project::ProjectExportOptions;
using wq::project::ProjectVersion;

QString project_originals(const QDir& folder, const QString& project) {
    QFile file(folder.filePath(project));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QXmlStreamReader xml(&file);
    QString path = QStringLiteral("Originals");
    while (!xml.atEnd()) {
        if (xml.readNext() == QXmlStreamReader::StartElement && xml.name() == QStringLiteral("MiscSettingEntry") &&
            xml.attributes().value(QStringLiteral("Name")) == QStringLiteral("Originals")) {
            const auto configured = xml.readElementText().trimmed();
            if (!configured.isEmpty()) {
                path = configured;
            }
        }
    }
    if (xml.hasError()) {
        return {};
    }
    const auto originals = QDir::cleanPath(folder.absoluteFilePath(QDir::fromNativeSeparators(path)));
    return QFileInfo(originals).isDir() ? originals : QString();
}

QString find_originals(const QString& path) {
    QDir folder(path);
    do {
        const auto projects = folder.entryList({QStringLiteral("*.wproj")}, QDir::Files);
        if (projects.size() == 1) {
            return project_originals(folder, projects.front());
        }
        if (!projects.isEmpty()) {
            const auto named = folder.dirName() + QStringLiteral(".wproj");
            return projects.contains(named, Qt::CaseInsensitive) ? project_originals(folder, named) : QString();
        }
    } while (folder.cdUp());
    return {};
}

QString require_originals(QWidget* parent, const QString& path, const QString& title) {
    const auto originals = find_originals(path);
    if (originals.isEmpty()) {
        QMessageBox::warning(parent, title, tx(Text::ProjectOriginalsNotInProject));
    }
    return originals;
}

struct ExportOptions {
    ProjectExportOptions project;
    bool shared_originals;
};

std::optional<ExportOptions> choose_export_options(QWidget* parent, bool has_xorpad) {
    QDialog dialog(parent);
    dialog.setWindowTitle(tx(Text::ProjectExport));

    auto* version = new QComboBox(&dialog);
    for (const auto target : wq::project::project_versions()) {
        const auto label =
            target == ProjectVersion::Wwise2023_1 ? tx(Text::ProjectVersionBeta) : QStringLiteral("Wwise %1");
        version->addItem(label.arg(qs(wq::project::version_name(target))), static_cast<int>(target));
    }

    auto* form = new QFormLayout();
    add_localized_row(*form, Text::ProjectVersion, version);
    auto* without_audio = localized(new QCheckBox(&dialog), Text::ProjectExportWithoutAudio);
    form->addRow(without_audio);
    auto* shared_originals = localized(new QCheckBox(&dialog), Text::ProjectExportSharedOriginals);
    form->addRow(shared_originals);
    auto* object_paths = localized(new QCheckBox(&dialog), Text::ProjectExportObjectPaths);
    form->addRow(object_paths);
    auto* source_paths = localized(new QCheckBox(&dialog), Text::ProjectExportSourcePaths);
    form->addRow(source_paths);
    QCheckBox* encrypt_banks = nullptr;
    if (has_xorpad) {
        encrypt_banks = localized(new QCheckBox(&dialog), Text::ProjectExportEncryptBanks);
        encrypt_banks->setChecked(true);
        form->addRow(encrypt_banks);
    }
    QObject::connect(shared_originals, &QCheckBox::toggled, source_paths,
                     [source_paths](bool shared) { source_paths->setEnabled(!shared); });

    auto* buttons = new QDialogButtonBox(&dialog);
    auto* export_button = buttons->addButton(tx(Text::ChangesExport), QDialogButtonBox::AcceptRole);
    export_button->setObjectName(QStringLiteral("primaryButton"));
    export_button->setDefault(true);
    buttons->addButton(tx(Text::CommonCancel), QDialogButtonBox::RejectRole);
    auto* layout = new QVBoxLayout(&dialog);
    layout->addLayout(form);
    layout->addWidget(buttons);

    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }

    ProjectExportOptions options;
    options.version = static_cast<ProjectVersion>(version->currentData().toInt());
    options.write_audio = !without_audio->isChecked();
    options.use_object_paths = object_paths->isChecked();
    options.use_source_paths = source_paths->isEnabled() && source_paths->isChecked();
    options.encrypt_banks = encrypt_banks ? encrypt_banks->isChecked() : true;
    return ExportOptions{options, shared_originals->isChecked()};
}

// An empty folder for the project: the chosen one, or a new folder in it.
QString project_output_folder(QWidget* parent, const QString& chosen) {
    const QDir folder(chosen);
    if (folder.isEmpty()) {
        return chosen;
    }
    QString name = QStringLiteral("Wwise Project");
    for (int index = 2; QFileInfo::exists(folder.filePath(name)); ++index) {
        if (QFileInfo(folder.filePath(name)).isDir() && QDir(folder.filePath(name)).isEmpty()) {
            break;
        }
        name = QStringLiteral("Wwise Project %1").arg(index);
    }
    const auto answer =
        QMessageBox::question(parent, tx(Text::ProjectExport),
                              tx(Text::ProjectFolderIsNotEmptyCreateThe).arg(QDir::toNativeSeparators(chosen), name));
    return answer == QMessageBox::Yes ? folder.filePath(name) : QString();
}

QString summary(const wq::project::ProjectExportReport& report) {
    return tx(Text::ProjectSoundsContainersEventsDialogue6Busses)
        .arg(report.sounds)
        .arg(report.containers)
        .arg(report.events)
        .arg(report.busses)
        .arg(report.rtpcs)
        .arg(report.blend_tracks)
        .arg(report.state_objects)
        .arg(report.effects)
        .arg(report.ducks)
        .arg(report.modulators)
        .arg(report.paths)
        .arg(report.music)
        .arg(report.triggers)
        .arg(report.soundbanks)
        .arg(report.audio_files)
        .arg(report.dialogue_events);
}

QString originals_summary(const wq::project::ProjectExportReport& report) {
    return tx(Text::ProjectOriginalsSummary).arg(report.audio_files).arg(report.reused_audio_files);
}

void report_to_log(Session& session, const wq::project::ProjectExportReport& report, bool shared) {
    if (!report.project_file.empty()) {
        session.log(
            wwiser::LogLevel::Info,
            tx(Text::ProjectExportWritten).arg(QDir::toNativeSeparators(qs(report.project_file))).arg(summary(report)));
    }
    if (shared) {
        session.log(wwiser::LogLevel::Info, originals_summary(report));
    }
    if (report.unnamed_hashed > 0) {
        session.log(wwiser::LogLevel::Info, tx(Text::ProjectWithoutAKnownNameEventsBusses).arg(report.unnamed_hashed));
    }
    for (const std::string& note : report.notes) {
        session.log(wwiser::LogLevel::Warning, tx(Text::ProjectExportError).arg(qs(note)));
    }
}

bool can_export(QWidget* parent, Session& session, const QString& title) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
        return false;
    }
    if (session.workspace().banks().empty()) {
        QMessageBox::information(parent, title, tx(Text::ProjectOpenBanksAndTheirPckPackages));
        return false;
    }
    return true;
}

void run_export(QWidget* parent, Session& session, ProjectExportOptions options, const QString& folder) {
    const bool audio_only = options.folder.empty();
    const QString title = tx(audio_only ? Text::ProjectExtractOriginals : Text::ProjectExport);
    ProgressWindow progress(title, tx(Text::ProjectExporting), parent);
    progress.show();

    options.language = ui_language();
    const wq::Workspace& workspace = session.workspace();
    // The modal window keeps the workspace unchanged while the worker reads it.
    QFutureWatcher<ExportResult> watcher;
    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    struct ProgressState {
        std::mutex mutex;
        std::string stage;
        std::size_t done = 0;
        std::size_t total = 0;
        std::atomic<bool> queued{false};
    };
    auto progress_state = std::make_shared<ProgressState>();
    ProgressWindow* dialog = &progress;
    watcher.setFuture(QtConcurrent::run([&workspace, options, audio_only, dialog, progress_state]() -> ExportResult {
        try {
            const auto update = [dialog, progress_state](std::string_view stage, std::size_t done, std::size_t total) {
                {
                    const std::lock_guard lock(progress_state->mutex);
                    progress_state->stage.assign(stage.data(), stage.size());
                    progress_state->done = done;
                    progress_state->total = total;
                }
                if (!progress_state->queued.exchange(true, std::memory_order_acq_rel)) {
                    QMetaObject::invokeMethod(
                        dialog,
                        [dialog, progress_state] {
                            progress_state->queued.store(false, std::memory_order_release);
                            QString text;
                            std::size_t current = 0;
                            std::size_t count = 0;
                            {
                                const std::lock_guard lock(progress_state->mutex);
                                text = qs(progress_state->stage);
                                current = progress_state->done;
                                count = progress_state->total;
                            }
                            dialog->set_text(tx(Text::ProjectStageProgress).arg(text).arg(current).arg(count));
                            dialog->set_progress(static_cast<qint64>(current), static_cast<qint64>(count));
                        },
                        Qt::QueuedConnection);
                }
            };
            return audio_only ? wq::project::extract_originals(workspace, options.originals, options.language, update)
                              : wq::project::export_project(workspace, options, update);
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }));
    loop.exec();
    progress.finish();

    const ExportResult result = watcher.result();
    if (const auto* error = std::get_if<std::string>(&result)) {
        session.log(wwiser::LogLevel::Error, tx(Text::ProjectExportError).arg(qs(*error)));
        QMessageBox::warning(parent, title, qs(*error));
        return;
    }
    const auto& report = std::get<wq::project::ProjectExportReport>(result);
    const bool shared = !options.originals.empty();
    report_to_log(session, report, shared);

    QString message =
        audio_only ? originals_summary(report) : tx(Text::ProjectTheProjectIsWrittenWhatWasnt).arg(summary(report));
    if (shared && !audio_only) {
        message += QStringLiteral("\n") + originals_summary(report);
    }
    QMessageBox box(QMessageBox::Information, title, message, QMessageBox::Ok, parent);
    QPushButton* open = box.addButton(tx(Text::CommonOpenFolder), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == open) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    }
}

}  // namespace

void export_project(QWidget* parent, Session& session) {
    if (!can_export(parent, session, tx(Text::ProjectExport))) {
        return;
    }
    const bool has_xorpad = session.workspace().has_xorpad() || session.workspace().has_encrypted_bank();
    auto options = choose_export_options(parent, has_xorpad);
    if (!options) {
        return;
    }
    const auto title = tx(options->shared_originals ? Text::ProjectChooseBaseForExport : Text::ProjectFolderForTheProject);
    const auto chosen = QFileDialog::getExistingDirectory(parent, title, last_folder(kProjectFolder));
    if (chosen.isEmpty()) {
        return;
    }
    if (options->shared_originals) {
        const auto originals = require_originals(parent, chosen, tx(Text::ProjectExport));
        if (originals.isEmpty()) {
            return;
        }
        options->project.originals = to_path(originals);
    }
    remember_folder(kProjectFolder, chosen);
    const auto folder = project_output_folder(parent, chosen);
    if (!folder.isEmpty()) {
        options->project.folder = to_path(folder);
        run_export(parent, session, options->project, folder);
    }
}

void extract_originals(QWidget* parent, Session& session) {
    const auto title = tx(Text::ProjectExtractOriginals);
    if (!can_export(parent, session, title)) {
        return;
    }
    const auto chosen =
        QFileDialog::getExistingDirectory(parent, tx(Text::ProjectChooseOriginals), last_folder(kProjectFolder));
    if (chosen.isEmpty()) {
        return;
    }
    const auto folder = require_originals(parent, chosen, title);
    if (!folder.isEmpty()) {
        remember_folder(kProjectFolder, chosen);
        ProjectExportOptions options;
        options.originals = to_path(folder);
        run_export(parent, session, options, folder);
    }
}

}  // namespace wq::gui::project_actions
