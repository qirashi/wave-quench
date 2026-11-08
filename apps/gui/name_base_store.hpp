#pragma once

#include <QString>

#include <filesystem>
#include <vector>

// Where the name bases (.wwnames) lie and which of them are on. The bases
// that come with the program are in WWNames next to it; the ones the user
// adds go to "names" next to the settings file, so both follow the name of
// the program. Every base is off until it's turned on; the choice is kept in
// the settings by a key that tells the two folders apart.

namespace wwgui {

struct NameBaseEntry {
    QString key;  // "app/<file>" or "user/<file>"
    std::filesystem::path file;
    bool bundled = false;
};

QString bundled_bases_folder();
QString user_bases_folder();

// The bases of both folders, those of the program first.
std::vector<NameBaseEntry> list_name_bases();

bool base_enabled(const QString& key);
void set_base_enabled(const QString& key, bool enabled);

// The files of the bases that are on and still exist.
std::vector<std::filesystem::path> enabled_base_files();

}  // namespace wwgui
