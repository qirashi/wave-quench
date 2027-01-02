#include "core/linked_files.h"

#include "core/media.h"
#include "core/parallel.h"

#include <wwiser/bank_edit.h>
#include <wwiser/hierarchy.h>
#include <wwiser/package.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <cstdint>
#include <exception>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <string_view>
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
    bool legacy_media = false;  // banks <= v88 may store streamed RIFF/WAVE as <id>.ogg or <id>.wav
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
        const bool legacy = bank.root->version() <= 88;
        for (const auto& dir : {folder, folder.parent_path()}) {
            auto& search = found.try_emplace(file_key(dir), Search{dir, bank.input.base, {}, false}).first->second;
            search.missing.insert(missing.begin(), missing.end());
            search.legacy_media |= legacy;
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

bool is_riff_wave(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::array<char, 12> header{};
    if (!in.read(header.data(), static_cast<std::streamsize>(header.size()))) {
        return false;
    }
    return std::string_view(header.data(), 4) == "RIFF" && std::string_view(header.data() + 8, 4) == "WAVE";
}

std::optional<std::filesystem::path> find_media_file(const Search& search, std::int64_t id) {
    const auto wem = search.folder / std::format("{}.wem", id);
    if (is_file(wem)) {
        return wem;
    }
    if (!search.legacy_media) {
        return std::nullopt;
    }
    for (const std::string_view ext : {".ogg", ".wav"}) {
        const auto candidate = search.folder / std::format("{}{}", id, ext);
        if (is_file(candidate) && is_riff_wave(candidate)) {
            return candidate;
        }
    }
    return std::nullopt;
}

// The files of a kind in a folder (not below it), sorted.
std::vector<std::filesystem::path> files_in(const std::filesystem::path& folder, FileKind kind) {
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (std::filesystem::directory_iterator it(folder, error), end; !error && it != end; it.increment(error)) {
        if (it->is_regular_file(error) && file_kind(it->path()) == kind) {
            files.push_back(it->path());
        }
    }
    std::ranges::sort(files);
    return files;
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
        for (const auto& package : files_in(search.folder, FileKind::Package)) {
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
            if (found_.contains(id)) {
                continue;
            }
            const auto file = find_media_file(search, id);
            if (file && open_.insert(file_key(*file)).second) {
                links_.media.push_back({*file, base_for(*file, search.base), FileKind::Media});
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

struct BankFolder {
    std::filesystem::path folder;
    std::filesystem::path base;
};

std::vector<InputFile> closed_banks(const Workspace& workspace) {
    std::map<std::string, BankFolder> folders;
    for (const auto& bank : workspace.banks()) {
        if (bank.in_package) {
            continue;
        }
        const auto folder = bank.input.file.parent_path();
        for (const auto& dir : {folder, folder.parent_path()}) {
            folders.try_emplace(file_key(dir), BankFolder{dir, bank.input.base});
        }
    }
    auto seen = workspace.open_files();
    std::vector<InputFile> banks;
    for (const auto& [key, folder] : folders) {
        for (auto& file : files_in(folder.folder, FileKind::Bank)) {
            if (seen.insert(file_key(file)).second) {
                auto input_base = base_for(file, folder.base);
                banks.push_back({std::move(file), std::move(input_base), FileKind::Bank});
            }
        }
    }
    return banks;
}

std::uint32_t byte_swapped(std::uint32_t value) {
    return (value >> 24) | ((value >> 8) & 0xFF00u) | ((value << 8) & 0xFF0000u) | (value << 24);
}

// Looks for any of the ids as 4 bytes in either byte order. Most positions
// are told apart by their low 16 bits alone.
class IdBytes {
public:
    explicit IdBytes(std::span<const std::int64_t> ids) {
        for (const auto id : ids) {
            const auto value = static_cast<std::uint32_t>(id);
            add(value);
            add(byte_swapped(value));
        }
    }

    bool found_in(std::span<const std::uint8_t> bytes) const {
        for (std::size_t i = 0; i + 4 <= bytes.size(); ++i) {
            const auto value = static_cast<std::uint32_t>(bytes[i]) | (static_cast<std::uint32_t>(bytes[i + 1]) << 8) |
                               (static_cast<std::uint32_t>(bytes[i + 2]) << 16) |
                               (static_cast<std::uint32_t>(bytes[i + 3]) << 24);
            if (low_[value & 0xFFFFu] && values_.contains(value)) {
                return true;
            }
        }
        return false;
    }

private:
    void add(std::uint32_t value) {
        values_.insert(value);
        low_.set(value & 0xFFFFu);
    }

    std::unordered_set<std::uint32_t> values_;
    std::bitset<0x10000> low_;
};

// The banks whose bytes hold one of the ids; a bank that can't be read is logged.
std::vector<InputFile> banks_with_bytes(std::span<const InputFile> banks, const IdBytes& ids,
                                        const wwiser::ParseOptions& options, const wwiser::Logger& logger,
                                        std::stop_token stop) {
    std::vector<char> hits(banks.size());
    std::vector<std::string> errors(banks.size());
    const auto look = [&](std::size_t i) {
        try {
            hits[i] = ids.found_in(wwiser::read_bank_without_media(banks[i].file, options));
        } catch (const std::exception& e) {
            errors[i] = std::format("{}: {}", wwiser::path_to_utf8(banks[i].file.filename()), e.what());
        }
    };
    parallel_for(banks.size(), look, stop);
    if (stop.stop_requested()) {
        return {};
    }
    std::vector<InputFile> found;
    for (std::size_t i = 0; i < banks.size(); ++i) {
        if (hits[i]) {
            found.push_back(banks[i]);
        } else if (!errors[i].empty() && logger) {
            logger(wwiser::LogLevel::Warning, errors[i]);
        }
    }
    return found;
}

// Whether a media reference or the DIDX of the bank names one of the ids.
bool names_media(const wwiser::Root& bank, const std::unordered_set<std::int64_t>& ids) {
    for (const auto* item : wwiser::hirc_items(bank)) {
        for (const auto id : referenced_media(*item)) {
            if (ids.contains(id)) {
                return true;
            }
        }
    }
    return std::ranges::any_of(wwiser::bank_media(bank),
                               [&ids](const wwiser::BankMedia& media) { return ids.contains(media.id); });
}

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

LoadBatch load_sharing_banks(const Workspace& workspace, std::span<const std::int64_t> ids,
                             const wwiser::Logger& logger, std::stop_token stop) {
    if (ids.empty()) {
        return {};
    }
    const auto banks = closed_banks(workspace);
    const auto& options = workspace.bank_options();
    auto batch = load_inputs(banks_with_bytes(banks, IdBytes(ids), options, logger, stop), logger, options);
    const std::unordered_set<std::int64_t> wanted(ids.begin(), ids.end());
    std::erase_if(batch.banks, [&](const LoadedBank& bank) {
        try {
            return !names_media(*bank.root, wanted);
        } catch (const std::exception& e) {
            if (logger) {
                logger(wwiser::LogLevel::Warning,
                       std::format("{}: {}", wwiser::path_to_utf8(bank.input.file.filename()), e.what()));
            }
            return true;
        }
    });
    return batch;
}

}  // namespace wq
