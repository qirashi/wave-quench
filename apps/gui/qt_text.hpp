#pragma once

#include "application.hpp"

#include <wwiser/parser.hpp>

#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QString>

#include <concepts>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

// Conversions between the library's UTF-8 text and paths and Qt's, and the
// small file helpers of the dialogs.

namespace wwgui {

inline QString qs(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

// Only for paths: a std::string must not become a path.
template <class Path>
    requires std::same_as<Path, std::filesystem::path>
QString qs(const Path& path) {
    return qs(std::string_view(wwiser::path_to_utf8(path)));
}

inline std::filesystem::path to_path(const QString& text) {
    return std::filesystem::path(text.toStdWString());
}

inline QString id_text(std::int64_t id) {
    return QString::number(id);
}

inline bool write_file(const QString& path, std::span<const std::uint8_t> data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
           file.write(reinterpret_cast<const char*>(data.data()), static_cast<qint64>(data.size())) ==
               static_cast<qint64>(data.size());
}

// The folder a file dialog of this kind opened last.
inline QString last_folder(const QString& kind) {
    return settings().value(QStringLiteral("folders/") + kind).toString();
}

inline void remember_folder(const QString& kind, const QString& path) {
    const QFileInfo info(path);
    settings().setValue(QStringLiteral("folders/") + kind, info.isDir() ? path : info.absolutePath());
}

}  // namespace wwgui
