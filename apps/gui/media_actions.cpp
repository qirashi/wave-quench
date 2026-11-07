#include "media_actions.hpp"

#include "qt_text.hpp"
#include "session.hpp"

#include "audio/replacement.hpp"

#include <wwiser/xml_dumper.hpp>

#include <QApplication>
#include <QElapsedTimer>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QStringList>

#include <exception>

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
    const QString folder = choose_folder(parent, tr("Извлечь .wem: %1").arg(name), kWemFolder);
    if (folder.isEmpty()) {
        return;
    }
    const auto& workspace = session.workspace();
    int written = 0;
    int partial = 0;
    for (const auto id : ids) {
        const auto copy = workspace.preferred_copy(id);
        if (!copy) {
            continue;
        }
        try {
            if (write_file(folder + QStringLiteral("/%1.wem").arg(id), workspace.media_bytes(*copy))) {
                ++written;
                partial += copy->prefetch ? 1 : 0;
            }
        } catch (const std::exception& e) {
            session.log(wwiser::LogLevel::Error, qs(e.what()));
        }
    }
    session.log(partial ? wwiser::LogLevel::Warning : wwiser::LogLevel::Info,
                tr("Извлечено %1 .wem в %2%3")
                    .arg(written)
                    .arg(folder, partial ? tr(" (у %1 только начало: откройте их .pck)").arg(partial) : QString()));
}

void extract_banks(QWidget* parent, Session& session, std::span<const wwiser::Root* const> banks) {
    if (banks.empty()) {
        return;
    }
    const QString folder = choose_folder(parent, tr("Извлечь .wem банков"), kExtractFolder);
    if (folder.isEmpty()) {
        return;
    }
    const auto& workspace = session.workspace();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    int written = 0;
    for (const auto* bank : banks) {
        const auto index = workspace.bank_index(*bank);
        if (!index) {
            continue;
        }
        const QString bank_folder = QDir(folder).filePath(qs(workspace.banks()[*index].input.file.stem()));
        for (const auto& location : workspace.file_media({wwtools::FileKind::Bank, *index})) {
            QDir().mkpath(bank_folder);
            if (write_file(QDir(bank_folder).filePath(QStringLiteral("%1.wem").arg(location.id)),
                           workspace.media_bytes(location))) {
                ++written;
            }
        }
    }
    QApplication::restoreOverrideCursor();
    session.log(wwiser::LogLevel::Info, tr("Извлечено %1 .wem в %2").arg(written).arg(folder));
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
