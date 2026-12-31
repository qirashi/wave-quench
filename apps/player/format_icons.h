#pragma once

#include "icons/icons.h"

#include <QFileInfo>
#include <QIcon>
#include <QString>

#include <array>
#include <string_view>

namespace wq::player {

struct FormatIconInfo {
    std::string_view extension;
    const char* prog_id;
    const char* description;
    int resource_id;
};

inline constexpr std::array<FormatIconInfo, 11> kFormatIcons{{
    {"wem", "WaveQuenchPlayer.wem", "Wwise Audio (.wem)", 201},
    {"wav", "WaveQuenchPlayer.wav", "WAV Audio (.wav)", 202},
    {"flac", "WaveQuenchPlayer.flac", "FLAC Audio (.flac)", 203},
    {"ogg", "WaveQuenchPlayer.ogg", "Ogg Vorbis Audio (.ogg)", 204},
    {"mp3", "WaveQuenchPlayer.mp3", "MP3 Audio (.mp3)", 205},
    {"opus", "WaveQuenchPlayer.opus", "Opus Audio (.opus)", 206},
    {"m4a", "WaveQuenchPlayer.m4a", "MPEG-4 Audio (.m4a)", 207},
    {"aac", "WaveQuenchPlayer.aac", "AAC Audio (.aac)", 208},
    {"wma", "WaveQuenchPlayer.wma", "Windows Media Audio (.wma)", 209},
    {"aiff", "WaveQuenchPlayer.aiff", "AIFF Audio (.aiff)", 210},
    {"aif", "WaveQuenchPlayer.aif", "AIFF Audio (.aif)", 211},
}};

inline QIcon format_icon_for_ext(std::string_view ext) {
    return QIcon(QStringLiteral(":/player/formats/%1.ico")
                     .arg(QString::fromUtf8(ext.data(), static_cast<qsizetype>(ext.size()))));
}

inline QIcon format_icon_for_path(const QString& path) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    for (const auto& info : kFormatIcons) {
        if (suffix == QLatin1StringView(info.extension.data(), static_cast<qsizetype>(info.extension.size()))) {
            return format_icon_for_ext(info.extension);
        }
    }
    return wq::icons::get(QStringLiteral("sound"));
}

}  // namespace wq::player
