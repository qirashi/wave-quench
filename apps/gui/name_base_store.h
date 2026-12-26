#pragma once

#include <QByteArrayView>
#include <QMap>
#include <QString>

#include <filesystem>
#include <vector>

// Where the name bases (.wqn) lie and which of them are on. The bases
// that come with the program are in WaveQuench/names next to it; downloaded
// updates for them go to "names-updates" next to the settings file; the ones
// the user adds go to "names" next to the settings file, so all follow the
// name of the program. Every base is off until it's turned on; the choice is
// kept in the settings by a key that tells the official and user bases apart.

namespace wq::gui {

struct NameBaseEntry {
    QString key;  // "app/<file>" or "user/<file>"
    std::filesystem::path file;
    bool bundled = false;
    bool updated = false;
};

struct UpdatedBaseRecord {
    QString sha;
    QString baseline_sha;
};

struct NameBaseUpdateState {
    QString etag;
    QMap<QString, QString> bundled_shas;
    QMap<QString, UpdatedBaseRecord> files;
};

QString bundled_bases_folder();
QString updated_bases_folder();
QString user_bases_folder();

// Git blob SHA-1 ("blob <size>\0<data>") in lowercase hex.
QString git_blob_sha1(QByteArrayView data);
// Raw Git blob SHA-1 of a file on disk; empty if unreadable.
QString file_raw_git_blob_sha1(const std::filesystem::path& file);
// Matches GitHub's Git blob SHA-1 against raw bytes, or LF-normalized bytes if
// the file on disk uses CRLF line endings.
bool file_matches_git_sha(const std::filesystem::path& file, const QString& expected_sha);

NameBaseUpdateState read_update_state(const std::filesystem::path& updated_dir);
bool write_update_state(const std::filesystem::path& updated_dir, const NameBaseUpdateState& state);

// The user's bases of the program under its old name (.wwnames in
// `old_folder`) are copied to user_bases_folder() as .wqn, and the bases that
// were on stay on.
void take_over_old_bases(const QString& old_folder);

// The bases of the official folders (bundled overlaid with valid updates),
// followed by the user's bases.
std::vector<NameBaseEntry> list_name_bases();
std::vector<NameBaseEntry> list_name_bases(const std::filesystem::path& bundled_dir,
                                           const std::filesystem::path& updated_dir,
                                           const std::filesystem::path& user_dir);

bool base_enabled(const QString& key);
void set_base_enabled(const QString& key, bool enabled);

// The files of the bases that are on and still exist.
std::vector<std::filesystem::path> enabled_base_files();

}  // namespace wq::gui
