#pragma once

#include "name_base_store.h"

#include <QMap>
#include <QString>

#include <filesystem>
#include <vector>

// Where the XOR key bases (<name>/xorpad.bin) lie. Bundled keys come with the
// program in WaveQuench/xorpads next to it; downloaded updates go to
// "xorpads-updates" next to the settings file; user keys go to "xorpads" next
// to the settings file.

namespace wq::gui {

struct XorpadEntry {
    QString key;  // "app/<name>" or "user/<name>"
    QString name;
    std::filesystem::path file;
    bool bundled = false;
    bool updated = false;
};

struct XorpadUpdateState {
    QString etag;
    QMap<QString, QString> bundled_shas;
    QMap<QString, UpdatedBaseRecord> files;
};

QString bundled_xorpads_folder();
QString updated_xorpads_folder();
QString user_xorpads_folder();

bool is_safe_xorpad_name(const QString& name);

XorpadUpdateState read_xorpad_update_state(const std::filesystem::path& updated_dir);
bool write_xorpad_update_state(const std::filesystem::path& updated_dir, const XorpadUpdateState& state);

// Bundled keys overlaid with valid downloaded updates, followed by user keys.
std::vector<XorpadEntry> list_xorpads();
std::vector<XorpadEntry> list_xorpads(const std::filesystem::path& bundled_dir,
                                      const std::filesystem::path& updated_dir, const std::filesystem::path& user_dir);

}  // namespace wq::gui
