#pragma once

#include "qt_text.hpp"

#include "core/loader.hpp"

#include <QDir>
#include <QStringList>

// Where an opened file is, as the explorer shows it: the opened folder and the
// folders below it ("common", "ru"); for a file opened by itself, its folder.

namespace wwgui {

// The name of a folder; the whole path for a drive ("D:/").
inline QString folder_title(const std::filesystem::path& folder) {
    const auto name = folder.filename();
    return name.empty() ? QDir::fromNativeSeparators(qs(folder)) : qs(name);
}

inline QStringList input_place(const wwtools::InputFile& input) {
    if (!input.in_folder) {
        return {folder_title(input.file.parent_path())};
    }
    QStringList place{folder_title(input.base)};
    for (const auto& part : input.file.lexically_relative(input.base).parent_path()) {
        if (!part.empty() && part != ".") {
            place << qs(part);
        }
    }
    return place;
}

}  // namespace wwgui
