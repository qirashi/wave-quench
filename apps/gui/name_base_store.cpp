#include "name_base_store.hpp"

#include "application.hpp"
#include "qt_text.hpp"

#include "core/name_bases.hpp"

#include <QCoreApplication>
#include <QDir>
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
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("WWNames"));
}

QString user_bases_folder() {
    return QFileInfo(settings().fileName()).dir().filePath(QStringLiteral("names"));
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
