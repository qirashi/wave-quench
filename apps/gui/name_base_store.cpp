#include "name_base_store.h"

#include "application.h"
#include "qt_text.h"

#include "core/name_bases.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStringList>

namespace wwgui {
namespace {

const QString kEnabledKey = QStringLiteral("names/enabled");
const QString kBundledPrefix = QStringLiteral("app/");
const QString kUserPrefix = QStringLiteral("user/");

QStringList enabled_keys() {
    return settings().value(kEnabledKey).toStringList();
}

void add_folder(const QString& folder, const QString& prefix, bool bundled, std::vector<NameBaseEntry>& entries) {
    for (const auto& file : wwtools::find_name_bases(to_path(folder))) {
        entries.push_back({prefix + qs(wwiser::path_to_utf8(file.filename())), file, bundled});
    }
}

}  // namespace

QString bundled_bases_folder() {
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("WaveQuench/names"));
}

QString user_bases_folder() {
    return QFileInfo(settings().fileName()).dir().filePath(QStringLiteral("names"));
}

void take_over_old_bases(const QString& old_folder) {
    const QString old_extension = QStringLiteral(".wwnames");
    const QString extension = qs(wwtools::kNameBaseExtension);
    const QDir from(old_folder);
    const QDir to(user_bases_folder());
    const QStringList files = from.entryList({QLatin1Char('*') + old_extension}, QDir::Files);
    if (!files.isEmpty() && !to.mkpath(QStringLiteral("."))) {
        qWarning("Couldn't create %s", qPrintable(to.path()));
        return;
    }
    for (const auto& file : files) {
        const QString target = to.filePath(QFileInfo(file).completeBaseName() + extension);
        if (!QFile::copy(from.filePath(file), target)) {
            qWarning("Couldn't copy %s to %s", qPrintable(from.filePath(file)), qPrintable(target));
        }
    }
    QStringList keys = enabled_keys();
    for (auto& key : keys) {
        if (key.endsWith(old_extension)) {
            key = key.chopped(old_extension.size()) + extension;
        }
    }
    settings().setValue(kEnabledKey, keys);
    settings().sync();
}

std::vector<NameBaseEntry> list_name_bases() {
    std::vector<NameBaseEntry> entries;
    add_folder(bundled_bases_folder(), kBundledPrefix, true, entries);
    add_folder(user_bases_folder(), kUserPrefix, false, entries);
    return entries;
}

bool base_enabled(const QString& key) {
    return enabled_keys().contains(key);
}

void set_base_enabled(const QString& key, bool enabled) {
    QStringList keys = enabled_keys();
    keys.removeAll(key);
    if (enabled) {
        keys.append(key);
    }
    settings().setValue(kEnabledKey, keys);
}

std::vector<std::filesystem::path> enabled_base_files() {
    const QStringList keys = enabled_keys();
    std::vector<std::filesystem::path> files;
    for (const auto& entry : list_name_bases()) {
        if (keys.contains(entry.key)) {
            files.push_back(entry.file);
        }
    }
    return files;
}

}  // namespace wwgui
