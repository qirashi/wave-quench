#include "project_actions.hpp"

#include "qt_text.hpp"
#include "session.hpp"

#include "project/project_export.hpp"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>

#include <exception>
#include <string>
#include <variant>

namespace wwgui::project_actions {
namespace {

const QString kProjectFolder = QStringLiteral("project");

QString tr(const char* text) {
    return QCoreApplication::translate("ProjectActions", text);
}

using ExportResult = std::variant<wwtools::project::ProjectExportReport, std::string>;

// An empty folder for the project: the chosen one, or a new folder in it.
QString project_folder(QWidget* parent) {
    const QString chosen = QFileDialog::getExistingDirectory(parent, tr("Папка для проекта Wwise"),
                                                             last_folder(kProjectFolder));
    if (chosen.isEmpty()) {
        return {};
    }
    remember_folder(kProjectFolder, chosen);
    if (QDir(chosen).isEmpty()) {
        return chosen;
    }
    const QString inner = QDir(chosen).filePath(QStringLiteral("Wwise Project"));
    const auto answer = QMessageBox::question(
        parent, tr("Проект Wwise"),
        tr("Папка %1 не пуста. Создать проект во вложенной папке «Wwise Project»?").arg(QDir::toNativeSeparators(chosen)));
    return answer == QMessageBox::Yes ? inner : QString();
}

QString summary(const wwtools::project::ProjectExportReport& report) {
    return tr("Звуков %1, контейнеров %2, событий %3 (диалоговых %16), шин %4, кривых RTPC %5, дорожек Blend %6, "
              "со свойствами по состояниям %7, эффектов %8, приглушений %9, модуляторов %10, с путями 3D %11, "
              "музыкальных объектов %12, триггеров %13, банков %14, WAV %15.")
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

void report_to_log(Session& session, const wwtools::project::ProjectExportReport& report) {
    session.log(wwiser::LogLevel::Info, tr("Проект Wwise записан: %1. %2")
                                            .arg(QDir::toNativeSeparators(QString::fromStdWString(
                                                report.project_file.wstring())))
                                            .arg(summary(report)));
    if (report.unnamed_hashed > 0) {
        session.log(wwiser::LogLevel::Info,
                    tr("Без известного имени: %1 (события, шины, группы State/Switch, параметры). Им даны "
                       "имена вида id_xxxxxxx_<ID> с тем же хешем: ID после сборки не изменятся.")
                        .arg(report.unnamed_hashed));
    }
    for (const std::string& note : report.notes) {
        session.log(wwiser::LogLevel::Warning, tr("Проект Wwise: %1").arg(qs(note)));
    }
}

}  // namespace

void export_wwise_project(QWidget* parent, Session& session) {
    if (session.busy()) {
        session.log(wwiser::LogLevel::Warning, tr("Подождите, файлы ещё загружаются"));
        return;
    }
    if (session.workspace().banks().empty()) {
        QMessageBox::information(parent, tr("Проект Wwise"), tr("Откройте банки (и их пакеты .pck)."));
        return;
    }
    const QString folder = project_folder(parent);
    if (folder.isEmpty()) {
        return;
    }

    QProgressDialog progress(tr("Экспорт в проект Wwise…"), QString(), 0, 0, parent);
    progress.setWindowTitle(tr("Проект Wwise"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setAutoReset(false);
    progress.show();

    wwtools::project::ProjectExportOptions options;
    options.folder = to_path(folder);
    const wwtools::Workspace& workspace = session.workspace();
    // The modal window keeps the workspace unchanged while the worker reads it.
    QFutureWatcher<ExportResult> watcher;
    QEventLoop loop;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &loop, &QEventLoop::quit);
    QProgressDialog* dialog = &progress;
    watcher.setFuture(QtConcurrent::run([&workspace, options, dialog]() -> ExportResult {
        try {
            return wwtools::project::export_wwise_project(
                workspace, options, [dialog](std::string_view stage, std::size_t done, std::size_t total) {
                    const QString text = qs(std::string(stage));
                    QMetaObject::invokeMethod(
                        dialog,
                        [dialog, text, done, total] {
                            dialog->setLabelText(QCoreApplication::translate("ProjectActions", "%1: %2 из %3")
                                                     .arg(text)
                                                     .arg(done)
                                                     .arg(total));
                            dialog->setMaximum(static_cast<int>(total));
                            dialog->setValue(static_cast<int>(done));
                        },
                        Qt::QueuedConnection);
                });
        } catch (const std::exception& e) {
            return std::string(e.what());
        }
    }));
    loop.exec();
    progress.close();

    const ExportResult result = watcher.result();
    if (const auto* error = std::get_if<std::string>(&result)) {
        session.log(wwiser::LogLevel::Error, tr("Проект Wwise: %1").arg(qs(*error)));
        QMessageBox::warning(parent, tr("Проект Wwise"), qs(*error));
        return;
    }
    const auto& report = std::get<wwtools::project::ProjectExportReport>(result);
    report_to_log(session, report);

    QMessageBox box(QMessageBox::Information, tr("Проект Wwise"),
                    tr("Проект записан.\n%1\nЧто не перенесено — в логе.").arg(summary(report)), QMessageBox::Ok,
                    parent);
    QPushButton* open = box.addButton(tr("Открыть папку"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == open) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    }
}

}  // namespace wwgui::project_actions
