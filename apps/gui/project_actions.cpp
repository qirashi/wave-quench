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
#include <QFileDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <exception>
#include <optional>
#include <string>
#include <variant>

namespace wq::gui::project_actions {
namespace {

const QString kProjectFolder = QStringLiteral("project");

using ExportResult = std::variant<wq::project::ProjectExportReport, std::string>;
using wq::project::ProjectExportOptions;
using wq::project::ProjectVersion;

std::optional<ProjectExportOptions> choose_export_options(QWidget* parent) {
    QDialog dialog(parent);
    dialog.setWindowTitle(tx(Text::ProjectExport));

    auto* version = new QComboBox(&dialog);
    for (const auto target : wq::project::project_versions()) {
        const auto label =
            target == ProjectVersion::Wwise2023_1 ? tx(Text::ProjectVersionBeta) : QStringLiteral("Wwise %1");
        version->addItem(label.arg(qs(wq::project::version_name(target))), static_cast<int>(target));
    }

    auto* form = new QFormLayout();
    form->addRow(tx(Text::ProjectVersion), version);
    auto* without_audio = new QCheckBox(tx(Text::ProjectExportWithoutAudio), &dialog);
    form->addRow(without_audio);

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
    return options;
}

// An empty folder for the project: the chosen one, or a new folder in it.
QString project_folder(QWidget* parent) {
    const QString chosen =
        QFileDialog::getExistingDirectory(parent, tx(Text::ProjectFolderForTheProject), last_folder(kProjectFolder));
    if (chosen.isEmpty()) {
        return {};
    }
    remember_folder(kProjectFolder, chosen);
    if (QDir(chosen).isEmpty()) {
        return chosen;
    }
    const QString inner = QDir(chosen).filePath(QStringLiteral("Wwise Project"));
    const auto answer =
        QMessageBox::question(parent, tx(Text::ProjectExport),
                              tx(Text::ProjectFolderIsNotEmptyCreateThe).arg(QDir::toNativeSeparators(chosen)));
    return answer == QMessageBox::Yes ? inner : QString();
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

void report_to_log(Session& session, const wq::project::ProjectExportReport& report) {
    session.log(wwiser::LogLevel::Info,
                tx(Text::ProjectExportWritten)
                    .arg(QDir::toNativeSeparators(QString::fromStdWString(report.project_file.wstring())))
                    .arg(summary(report)));
    if (report.unnamed_hashed > 0) {
        session.log(wwiser::LogLevel::Info, tx(Text::ProjectWithoutAKnownNameEventsBusses).arg(report.unnamed_hashed));
    }
    for (const std::string& note : report.notes) {
        session.log(wwiser::LogLevel::Warning, tx(Text::ProjectExportError).arg(qs(note)));
    }
}

}  // namespace

void export_project(QWidget* parent, Session& session) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tx(Text::CommonPleaseWaitTheFilesAreStill));
        return;
    }
    if (session.workspace().banks().empty()) {
        QMessageBox::information(parent, tx(Text::ProjectExport), tx(Text::ProjectOpenBanksAndTheirPckPackages));
        return;
    }
    auto options = choose_export_options(parent);
    if (!options) {
        return;
    }
    const QString folder = project_folder(parent);
    if (folder.isEmpty()) {
        return;
    }

    ProgressWindow progress(tx(Text::ProjectExport), tx(Text::ProjectExporting), parent);
    progress.show();

    options->language = ui_language();
    options->folder = to_path(folder);
    const wq::Workspace& workspace = session.workspace();
    // The modal window keeps the workspace unchanged while the worker reads it.
    QFutureWatcher<ExportResult> watcher;
    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    ProgressWindow* dialog = &progress;
    watcher.setFuture(QtConcurrent::run([&workspace, options = *options, dialog]() -> ExportResult {
        try {
            return wq::project::export_project(
                workspace, options, [dialog](std::string_view stage, std::size_t done, std::size_t total) {
                    const QString text = qs(std::string(stage));
                    QMetaObject::invokeMethod(
                        dialog,
                        [dialog, text, done, total] {
                            dialog->set_text(tx(Text::ProjectStageProgress).arg(text).arg(done).arg(total));
                            dialog->set_progress(static_cast<qint64>(done), static_cast<qint64>(total));
                        },
                        Qt::QueuedConnection);
                });
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }));
    loop.exec();
    progress.finish();

    const ExportResult result = watcher.result();
    if (const auto* error = std::get_if<std::string>(&result)) {
        session.log(wwiser::LogLevel::Error, tx(Text::ProjectExportError).arg(qs(*error)));
        QMessageBox::warning(parent, tx(Text::ProjectExport), qs(*error));
        return;
    }
    const auto& report = std::get<wq::project::ProjectExportReport>(result);
    report_to_log(session, report);

    QMessageBox box(QMessageBox::Information, tx(Text::ProjectExport),
                    tx(Text::ProjectTheProjectIsWrittenWhatWasnt).arg(summary(report)), QMessageBox::Ok, parent);
    QPushButton* open = box.addButton(tx(Text::CommonOpenFolder), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == open) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    }
}

}  // namespace wq::gui::project_actions
