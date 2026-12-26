#include "name_base_store.h"

#include "application.h"
#include "qt_text.h"

#include "core/name_bases.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QStringList>

#include <algorithm>
#include <map>

namespace wq::gui {
namespace {

const QString kEnabledKey = QStringLiteral("names/enabled");
const QString kBundledPrefix = QStringLiteral("app/");
const QString kUserPrefix = QStringLiteral("user/");
const QString kStateFileName = QStringLiteral("state.json");

QString filename_of(const std::filesystem::path& file) {
    return qs(wwiser::path_to_utf8(file.filename()));
}

QByteArray read_file_bytes(const std::filesystem::path& file, bool* ok = nullptr) {
    QFile in(qs(file));
    if (!in.open(QIODevice::ReadOnly)) {
        if (ok) {
            *ok = false;
        }
        return {};
    }
    if (ok) {
        *ok = true;
    }
    return in.readAll();
}

const UpdatedBaseRecord* find_record(const NameBaseUpdateState& state, const QString& filename) {
    const auto exact = state.files.constFind(filename);
    if (exact != state.files.cend()) {
        return &exact.value();
    }
    for (auto it = state.files.cbegin(); it != state.files.cend(); ++it) {
        if (it.key().compare(filename, Qt::CaseInsensitive) == 0) {
            return &it.value();
        }
    }
    return nullptr;
}

QString state_file_path(const std::filesystem::path& updated_dir) {
    return QDir(qs(updated_dir)).filePath(kStateFileName);
}

bool bytes_match_git_sha(const QByteArray& raw, const QString& expected_sha) {
    const QString wanted = expected_sha.toLower();
    if (wanted.isEmpty()) {
        return false;
    }
    if (git_blob_sha1(raw) == wanted) {
        return true;
    }
    if (raw.contains("\r\n")) {
        QByteArray normalized = raw;
        normalized.replace("\r\n", "\n");
        return git_blob_sha1(normalized) == wanted;
    }
    return false;
}

QStringList enabled_keys() {
    return settings().value(kEnabledKey).toStringList();
}

}  // namespace

QString bundled_bases_folder() {
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("WaveQuench/names"));
}

QString updated_bases_folder() {
    return QFileInfo(settings().fileName()).dir().filePath(QStringLiteral("names-updates"));
}

QString user_bases_folder() {
    return QFileInfo(settings().fileName()).dir().filePath(QStringLiteral("names"));
}

QString git_blob_sha1(QByteArrayView data) {
    QCryptographicHash hash(QCryptographicHash::Sha1);
    const QByteArray header = QByteArrayLiteral("blob ") + QByteArray::number(data.size()) + '\0';
    hash.addData(header);
    hash.addData(data);
    return QString::fromLatin1(hash.result().toHex());
}

QString file_raw_git_blob_sha1(const std::filesystem::path& file) {
    bool ok = false;
    const QByteArray raw = read_file_bytes(file, &ok);
    if (!ok) {
        return {};
    }
    return git_blob_sha1(raw);
}

bool file_matches_git_sha(const std::filesystem::path& file, const QString& expected_sha) {
    bool ok = false;
    const QByteArray raw = read_file_bytes(file, &ok);
    if (!ok) {
        return false;
    }
    return bytes_match_git_sha(raw, expected_sha);
}

NameBaseUpdateState read_update_state(const std::filesystem::path& updated_dir) {
    NameBaseUpdateState state;
    QFile file(state_file_path(updated_dir));
    if (!file.open(QIODevice::ReadOnly)) {
        return state;
    }
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) {
        return state;
    }
    const QJsonObject root = doc.object();
    state.etag = root.value(QStringLiteral("etag")).toString();

    const QJsonObject bundled = root.value(QStringLiteral("bundled_shas")).toObject();
    for (auto it = bundled.constBegin(); it != bundled.constEnd(); ++it) {
        if (it.value().isString()) {
            state.bundled_shas.insert(it.key(), it.value().toString().toLower());
        }
    }

    const QJsonObject files = root.value(QStringLiteral("files")).toObject();
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        if (!it.value().isObject()) {
            continue;
        }
        const QJsonObject item = it.value().toObject();
        const QString sha = item.value(QStringLiteral("sha")).toString().toLower();
        const QString baseline = item.value(QStringLiteral("baseline_sha")).toString().toLower();
        if (!sha.isEmpty()) {
            state.files.insert(it.key(), {sha, baseline});
        }
    }
    return state;
}

bool write_update_state(const std::filesystem::path& updated_dir, const NameBaseUpdateState& state) {
    const QString folder = qs(updated_dir);
    if (!QDir().mkpath(folder)) {
        return false;
    }
    QJsonObject bundled;
    for (auto it = state.bundled_shas.cbegin(); it != state.bundled_shas.cend(); ++it) {
        bundled.insert(it.key(), it.value().toLower());
    }
    QJsonObject files;
    for (auto it = state.files.cbegin(); it != state.files.cend(); ++it) {
        QJsonObject item;
        item.insert(QStringLiteral("sha"), it.value().sha.toLower());
        item.insert(QStringLiteral("baseline_sha"), it.value().baseline_sha.toLower());
        files.insert(it.key(), item);
    }
    QJsonObject root;
    root.insert(QStringLiteral("etag"), state.etag);
    root.insert(QStringLiteral("bundled_shas"), bundled);
    root.insert(QStringLiteral("files"), files);

    QSaveFile out(state_file_path(updated_dir));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Indented);
    return out.write(json) == json.size() && out.commit();
}

void take_over_old_bases(const QString& old_folder) {
    const QString old_extension = QStringLiteral(".wwnames");
    const QString extension = qs(wq::kNameBaseExtension);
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

std::vector<NameBaseEntry> list_name_bases(const std::filesystem::path& bundled_dir,
                                           const std::filesystem::path& updated_dir,
                                           const std::filesystem::path& user_dir) {
    struct OfficialFile {
        QString name;
        std::filesystem::path bundled;
        std::filesystem::path updated;
    };
    std::map<QString, OfficialFile> official;
    for (const auto& file : wq::find_name_bases(bundled_dir)) {
        const QString name = filename_of(file);
        auto& slot = official[name.toLower()];
        slot.name = name;
        slot.bundled = file;
    }
    for (const auto& file : wq::find_name_bases(updated_dir)) {
        const QString name = filename_of(file);
        auto& slot = official[name.toLower()];
        if (slot.name.isEmpty()) {
            slot.name = name;
        }
        slot.updated = file;
    }

    const NameBaseUpdateState state = read_update_state(updated_dir);
    std::vector<NameBaseEntry> entries;
    entries.reserve(official.size());
    for (const auto& [_, item] : official) {
        const bool has_bundled = !item.bundled.empty();
        const bool has_updated = !item.updated.empty();
        bool use_updated = false;
        if (has_bundled && has_updated) {
            const UpdatedBaseRecord* record = find_record(state, item.name);
            if (record && !record->sha.isEmpty() &&
                record->baseline_sha == file_raw_git_blob_sha1(item.bundled) &&
                !file_matches_git_sha(item.bundled, record->sha)) {
                use_updated = true;
            }
        } else if (has_updated) {
            use_updated = true;
        }
        entries.push_back({kBundledPrefix + item.name, use_updated ? item.updated : item.bundled, true, use_updated});
    }

    std::ranges::sort(entries, [](const NameBaseEntry& a, const NameBaseEntry& b) {
        return a.key.compare(b.key, Qt::CaseInsensitive) < 0;
    });

    for (const auto& file : wq::find_name_bases(user_dir)) {
        entries.push_back({kUserPrefix + filename_of(file), file, false, false});
    }
    return entries;
}

std::vector<NameBaseEntry> list_name_bases() {
    return list_name_bases(to_path(bundled_bases_folder()), to_path(updated_bases_folder()),
                           to_path(user_bases_folder()));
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

}  // namespace wq::gui
