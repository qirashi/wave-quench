#pragma once

#include "core/loader.h"

namespace wq {

// Visit path components from the nearest directory up, including the opened folder.
template <typename Match>
std::string language_folder(const std::filesystem::path& file, const std::filesystem::path& root, Match matches) {
    auto base = root.lexically_normal();
    if (base.has_relative_path() && !base.has_filename()) {
        base = base.parent_path();
    }
    for (auto path = file.lexically_normal().parent_path(); path.has_relative_path(); path = path.parent_path()) {
        std::string name = wwiser::path_to_utf8(path.filename());
        if (!name.empty() && name != "." && name != ".." && matches(name)) {
            return name;
        }
        if (path == base) {
            break;
        }
    }
    return {};
}

template <typename Match>
std::string language_folder(const InputFile& input, Match matches) {
    return language_folder(input.file, input.in_folder ? input.base : std::filesystem::path{}, matches);
}

template <typename Match>
std::string language_folder_suffix(const std::filesystem::path& file, const std::filesystem::path& root,
                                   Match matches) {
    std::string joined;
    const auto match = language_folder(file, root, [&](const std::string& folder) {
        if (joined.empty()) {
            joined = folder;
            return false;  // the single directory is already considered by language_folder
        }
        joined = folder + '_' + joined;
        return matches(joined);
    });
    return match.empty() ? std::string{} : joined;
}

}  // namespace wq
