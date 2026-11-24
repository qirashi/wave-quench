#include "core/linked_files.h"

#include <wwiser/hierarchy.h>
#include <wwiser/package.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <cstdint>
#include <exception>
#include <format>
#include <map>
#include <set>
#include <string>
#include <unordered_set>

namespace wq {
namespace {

using Ids = std::set<std::int64_t>;

bool streamed_copy_open(const Workspace& workspace, std::int64_t id) {
    return std::ranges::any_of(workspace.locate_media(id),
                               [](const MediaLocation& copy) { return copy.file.kind != FileKind::Bank; });
}

// Whether an open file holds what the source plays: a streamed copy for a
// streamed or prefetched source; any copy for an in-memory one, which a game
// may also load itself from a loose file (Unreal's event packages).
bool source_media_open(const Workspace& workspace, const wwiser::MediaRef& source) {
    if (source.storage != wwiser::MediaStorage::Bank) {
        return streamed_copy_open(workspace, source.source_id);
    }
    return !workspace.locate_media(source.source_id).empty();
}

// .wem the sources of a bank play that no open file holds.
Ids missing_media(const Workspace& workspace, const wwiser::Root& bank) {
    Ids ids;
    for (const auto* item : wwiser::hirc_items(bank)) {
        for (const auto& source : wwiser::Hierarchy::sources(*item)) {
            if (source.source_id > 0 && !source_media_open(workspace, source)) {
                ids.insert(source.source_id);
            }
        }
    }
    return ids;
}

// A folder to look in and the .wem its banks miss.
struct Search {
    std::filesystem::path folder;
    std::filesystem::path base;  // the folder its first bank was opened from
    Ids missing;
};

// The folder of each bank and the one above, by file_key: in a stable order.
std::map<std::string, Search> searches(const Workspace& workspace, std::span<const std::size_t> banks) {
    std::map<std::string, Search> found;
    for (const std::size_t index : banks) {
        const auto& bank = workspace.banks().at(index);
        const auto missing = missing_media(workspace, *bank.root);
        if (missing.empty()) {
            continue;
        }
        const auto folder = bank.input.file.parent_path();
        for (const auto& dir : {folder, folder.parent_path()}) {
            auto& search = found.try_emplace(file_key(dir), Search{dir, bank.input.base, {}}).first->second;
            search.missing.insert(missing.begin(), missing.end());
        }
    }
    return found;
}

// The folder the bank was opened from if `file` is below it (saving keeps the
// path below it), else the folder of the file.
std::filesystem::path base_for(const std::filesystem::path& file, const std::filesystem::path& base) {
    const auto relative = file.lexically_relative(base);
    const bool below = !relative.empty() && *relative.begin() != "..";
    return below ? base : file.parent_path();
}

bool is_file(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::is_regular_file(file, error);
}

std::vector<std::filesystem::path> packages_in(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> packages;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        if (it->is_regular_file(error) && file_kind(it->path()) == FileKind::Package) {
            packages.push_back(it->path());
        }
    }
    std::ranges::sort(packages);
    return packages;
}

// The streamed .wem of `wanted` that a package lists.
Ids listed_media(const std::filesystem::path& package, const Ids& wanted) {
    Ids ids;
    for (const auto& entry : wwiser::Package::read_entries(package)) {
        const auto id = static_cast<std::int64_t>(entry.id);
        if (entry.table == wwiser::PackageTable::Sounds && wanted.contains(id)) {
            ids.insert(id);
        }
    }
    return ids;
}

class LinkFinder {
public:
    LinkFinder(const Workspace& workspace, const wwiser::Logger& logger)
        : open_(workspace.open_files()), logger_(logger) {}

    void find_packages(const Search& search) {
        for (const auto& package : packages_in(search.folder)) {
            if (!open_.insert(file_key(package)).second) {
                continue;  // open, or found for another folder
            }
            try {
                const auto ids = listed_media(package, search.missing);
                if (!ids.empty()) {
                    links_.packages.push_back({package, base_for(package, search.base), FileKind::Package});
                    found_.insert(ids.begin(), ids.end());
                }
            } catch (const std::exception& e) {
                log(std::format("{}: {}", wwiser::path_to_utf8(package.filename()), e.what()));
            }
        }
    }

    void find_media(const Search& search) {
        for (const std::int64_t id : search.missing) {
            const auto file = search.folder / std::format("{}.wem", id);
            if (!found_.contains(id) && is_file(file) && open_.insert(file_key(file)).second) {
                links_.media.push_back({file, base_for(file, search.base), FileKind::Media});
                found_.insert(id);
            }
        }
    }

    LinkedFiles result(std::size_t missing) {
        links_.missing = missing;
        links_.found = found_.size();
        return std::move(links_);
    }

private:
    void log(std::string_view message) const {
        if (logger_) {
            logger_(wwiser::LogLevel::Warning, message);
        }
    }

    std::unordered_set<std::string> open_;
    const wwiser::Logger& logger_;
    LinkedFiles links_;
    Ids found_;
};

}  // namespace

std::vector<InputFile> LinkedFiles::inputs() const {
    std::vector<InputFile> all = packages;
    all.insert(all.end(), media.begin(), media.end());
    return all;
}

LinkedFiles find_linked_files(const Workspace& workspace, std::span<const std::size_t> banks,
                              const wwiser::Logger& logger) {
    const auto folders = searches(workspace, banks);
    Ids missing;
    for (const auto& [key, search] : folders) {
        missing.insert(search.missing.begin(), search.missing.end());
    }
    LinkFinder finder(workspace, logger);
    for (const auto& [key, search] : folders) {
        finder.find_packages(search);
    }
    for (const auto& [key, search] : folders) {
        finder.find_media(search);
    }
    return finder.result(missing.size());
}

}  // namespace wq
