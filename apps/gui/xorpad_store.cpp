#include "xorpad_store.h"

#include "application.h"
#include "qt_text.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <map>
#include <set>

namespace wq::gui {
namespace {

const QString kBundledPrefix = QStringLiteral("app/");
const QString kUserPrefix = QStringLiteral("user/");
const QString kXorpadFileName = QStringLiteral("xorpad.bin");
const QString kStateFileName = QStringLiteral("state.json");
constexpr int kMaxXorpadNameLength = 120;

QString state_file_path(const std::filesystem::path& updated_dir) {
    return QDir(qs(updated_dir)).filePath(kStateFileName);
}

bool is_windows_reserved_name(const QString& name) {
    const int dot = name.indexOf(QLatin1Char('.'));
    const QString stem = (dot >= 0 ? name.left(dot) : name).toUpper();
    if (stem == QLatin1StringView("CON") || stem == QLatin1StringView("PRN") || stem == QLatin1StringView("AUX") ||
        stem == QLatin1StringView("NUL")) {
        return true;
    }
    if (stem.size() == 4 && (stem.startsWith(QLatin1StringView("COM")) || stem.startsWith(QLatin1StringView("LPT")))) {
        const QChar digit = stem.at(3);
        return digit >= QLatin1Char('1') && digit <= QLatin1Char('9');
    }
    return false;
}

const UpdatedBaseRecord* find_record(const XorpadUpdateState& state, const QString& name) {
    const auto exact = state.files.constFind(name);
    if (exact != state.files.cend()) {
        return &exact.value();
    }
    for (auto it = state.files.cbegin(); it != state.files.cend(); ++it) {
        if (it.key().compare(name, Qt::CaseInsensitive) == 0) {
            return &it.value();
        }
    }
    return nullptr;
}

std::map<QString, std::pair<QString, std::filesystem::path>> scan_xorpad_folder(const std::filesystem::path& folder) {
    std::map<QString, std::pair<QString, std::filesystem::path>> found;
    if (folder.empty()) {
        return found;
    }
    const QDir root(qs(folder));
    if (!root.exists()) {
        return found;
    }
    const auto dirs = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo& dir : dirs) {
        const QString name = dir.fileName();
        if (!is_safe_xorpad_name(name)) {
            continue;
        }
        const QFileInfo key(QDir(dir.absoluteFilePath()).filePath(kXorpadFileName));
        if (!key.isFile() || !key.isReadable() || key.size() <= 0) {
            continue;
        }
        found.emplace(name.toLower(), std::pair{name, to_path(key.absoluteFilePath())});
    }
    return found;
}

}  // namespace

QString bundled_xorpads_folder() {
    return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("WaveQuench/xorpads"));
}

QString updated_xorpads_folder() {
    return QFileInfo(settings().fileName()).dir().filePath(QStringLiteral("xorpads-updates"));
}

QString user_xorpads_folder() {
    return QFileInfo(settings().fileName()).dir().filePath(QStringLiteral("xorpads"));
}

bool is_safe_xorpad_name(const QString& name) {
    if (name.isEmpty() || name.size() > kMaxXorpadNameLength) {
        return false;
    }
    if (name.trimmed() != name) {
        return false;
    }
    if (name.startsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char('.')) || name.contains(QStringLiteral(".."))) {
        return false;
    }
    for (const QChar ch : name) {
        if (ch.unicode() < 0x20 || ch == QLatin1Char('/') || ch == QLatin1Char('\\') || ch == QLatin1Char(':') ||
            ch == QLatin1Char('*') || ch == QLatin1Char('?') || ch == QLatin1Char('"') || ch == QLatin1Char('<') ||
            ch == QLatin1Char('>') || ch == QLatin1Char('|')) {
            return false;
        }
    }
    if (is_windows_reserved_name(name)) {
        return false;
    }
    return QFileInfo(name).fileName() == name;
}

XorpadUpdateState read_xorpad_update_state(const std::filesystem::path& updated_dir) {
    XorpadUpdateState state;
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

bool write_xorpad_update_state(const std::filesystem::path& updated_dir, const XorpadUpdateState& state) {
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

std::vector<XorpadEntry> list_xorpads(const std::filesystem::path& bundled_dir,
                                      const std::filesystem::path& updated_dir, const std::filesystem::path& user_dir) {
    struct OfficialItem {
        QString name;
        std::filesystem::path bundled;
        std::filesystem::path updated;
    };
    std::map<QString, OfficialItem> official;
    for (const auto& [low, item] : scan_xorpad_folder(bundled_dir)) {
        auto& slot = official[low];
        slot.name = item.first;
        slot.bundled = item.second;
    }
    for (const auto& [low, item] : scan_xorpad_folder(updated_dir)) {
        auto& slot = official[low];
        if (slot.name.isEmpty()) {
            slot.name = item.first;
        }
        slot.updated = item.second;
    }

    const XorpadUpdateState state = read_xorpad_update_state(updated_dir);
    std::vector<XorpadEntry> entries;
    entries.reserve(official.size());
    for (const auto& [_, item] : official) {
        const bool has_bundled = !item.bundled.empty();
        const bool has_updated = !item.updated.empty();
        bool use_updated = false;
        if (has_bundled && has_updated) {
            const UpdatedBaseRecord* record = find_record(state, item.name);
            const QString bundled_sha = file_raw_git_blob_sha1(item.bundled);
            if (record && !record->sha.isEmpty() && !bundled_sha.isEmpty() && record->baseline_sha == bundled_sha &&
                bundled_sha != record->sha) {
                use_updated = true;
            }
        } else if (has_updated) {
            use_updated = true;
        }
        entries.push_back(
            {kBundledPrefix + item.name, item.name, use_updated ? item.updated : item.bundled, true, use_updated});
    }

    std::ranges::sort(entries, [](const XorpadEntry& a, const XorpadEntry& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });

    std::vector<XorpadEntry> user_entries;
    for (const auto& [_, item] : scan_xorpad_folder(user_dir)) {
        user_entries.push_back({kUserPrefix + item.first, item.first, item.second, false, false});
    }
    std::ranges::sort(user_entries, [](const XorpadEntry& a, const XorpadEntry& b) {
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    entries.insert(entries.end(), user_entries.begin(), user_entries.end());
    return entries;
}

std::vector<XorpadEntry> list_xorpads() {
    auto entries = list_xorpads(to_path(bundled_xorpads_folder()), to_path(updated_xorpads_folder()),
                                to_path(user_xorpads_folder()));
#ifdef __linux__
    const auto user_data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!user_data.isEmpty()) {
        const QString legacy_dir = QDir(user_data).filePath(QStringLiteral("xorpads"));
        if (QDir(legacy_dir).absolutePath() != QDir(user_xorpads_folder()).absolutePath()) {
            std::set<QString> existing_user;
            std::size_t first_user = entries.size();
            for (std::size_t i = 0; i < entries.size(); ++i) {
                if (!entries[i].bundled) {
                    first_user = std::min(first_user, i);
                    existing_user.insert(entries[i].name.toLower());
                }
            }
            bool added = false;
            for (const auto& [low, item] : scan_xorpad_folder(to_path(legacy_dir))) {
                if (!existing_user.contains(low)) {
                    entries.push_back({kUserPrefix + item.first, item.first, item.second, false, false});
                    added = true;
                }
            }
            if (added) {
                std::sort(entries.begin() + static_cast<std::ptrdiff_t>(first_user), entries.end(),
                          [](const XorpadEntry& a, const XorpadEntry& b) {
                              return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
                          });
            }
        }
    }
#endif
    return entries;
}

}  // namespace wq::gui
