#pragma once

#include <QString>

#include <filesystem>
#include <vector>

// Where the name bases (.wqn) lie and which of them are on. The bases
// that come with the program are in WaveQuench/names next to it; the ones the user
// adds go to "names" next to the settings file, so both follow the name of
// the program. Every base is off until it's turned on; the choice is kept in
// the settings by a key that tells the two folders apart.

namespace wq::gui {

struct NameBaseEntry {
    QString key;  // "app/<file>" or "user/<file>"
    std::filesystem::path file;
    bool bundled = false;
};

QString bundled_bases_folder();
QString user_bases_folder();

// The user's bases of the program under its old name (.wwnames in
// `old_folder`) are copied to user_bases_folder() as .wqn, and the bases that
// were on stay on.
void take_over_old_bases(const QString& old_folder);

// The bases of both folders, those of the program first.
std::vector<NameBaseEntry> list_name_bases();

bool base_enabled(const QString& key);
void set_base_enabled(const QString& key, bool enabled);

// The files of the bases that are on and still exist.
std::vector<std::filesystem::path> enabled_base_files();

}  // namespace wq::gui
