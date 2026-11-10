#include "core/loader.h"

#include "core/files.h"
#include "core/name_bases.h"
#include "core/strings.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <charconv>
#include <array>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <string_view>

namespace wq {
namespace {

std::string lower_extension(const std::filesystem::path& file) {
    return lowercase(wwiser::path_to_utf8(file.extension()));
}

// "123456.wem" -> 123456.
std::optional<std::int64_t> media_id(const std::filesystem::path& file) {
    const std::string stem = wwiser::path_to_utf8(file.stem());
    std::uint32_t id = 0;
    const auto [end, error] = std::from_chars(stem.data(), stem.data() + stem.size(), id);
    if (error != std::errc{} || end != stem.data() + stem.size()) {
        return std::nullopt;
    }
    return id;
}

void add_folder(const std::filesystem::path& folder, std::vector<InputFile>& inputs) {
    std::vector<InputFile> found;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             folder, std::filesystem::directory_options::skip_permission_denied)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        if (const auto kind = file_kind(entry.path())) {
            found.push_back({entry.path(), folder, *kind, true});
        }
    }
    std::ranges::sort(found, {}, &InputFile::file);
    inputs.insert(inputs.end(), found.begin(), found.end());
}

// The game keeps one xorpad.bin for all its banks, while the banks of a
// voice lie in subfolders (Aria/Aria_crew). The library looks only next to
// the bank, so the nearest key in the bank's folder or above is passed.
wwiser::ParseOptions bank_options(const std::filesystem::path& bank) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(bank, error);
    for (auto folder = (error ? bank : absolute).parent_path(); !folder.empty(); folder = folder.parent_path()) {
        const auto key = folder / "xorpad.bin";
        if (std::filesystem::is_regular_file(key, error)) {
            return {read_bytes(key)};
        }
        if (folder == folder.parent_path()) {
            break;  // the root of the drive
        }
    }
    return {};
}

void log(const wwiser::Logger& logger, wwiser::LogLevel level, std::string_view message) {
    if (logger) {
        logger(level, message);
    }
}

void load_input(const InputFile& input, LoadBatch& batch, const wwiser::Logger& logger) {
    switch (input.kind) {
        case FileKind::Bank:
            batch.banks.push_back({input, wwiser::parse_bank_file(input.file, bank_options(input.file), logger)});
            break;
        case FileKind::Package:
            batch.packages.push_back(
                {input, std::make_unique<wwiser::Package>(wwiser::Package::load(input.file))});
            break;
        case FileKind::Media:
            batch.media.push_back({input, media_id(input.file).value_or(0), std::filesystem::file_size(input.file)});
            break;
    }
}

// SoundbanksInfo.json/.xml in the folders of the banks and packages and one
// level up (the banks of a language lie in a subfolder), each existing file once.
std::vector<std::filesystem::path> soundbanks_info_files(std::span<const wwiser::Root* const> banks,
                                                         std::span<const std::filesystem::path> package_folders) {
    std::vector<std::filesystem::path> files;
    const auto add = [&files](const std::filesystem::path& file) {
        std::error_code error;
        if (!std::filesystem::is_regular_file(file, error)) {
            return;
        }
        const auto normal = std::filesystem::weakly_canonical(file, error);
        const auto& key = error ? file : normal;
        if (std::ranges::find(files, key) == files.end()) {
            files.push_back(key);
        }
    };
    std::vector<std::filesystem::path> folders;
    for (const wwiser::Root* bank : banks) {
        folders.push_back(wwiser::utf8_to_path(bank->path()));
    }
    folders.insert(folders.end(), package_folders.begin(), package_folders.end());
    for (const auto& folder : folders) {
        for (const auto& dir : {folder, folder.parent_path()}) {
            add(dir / "SoundbanksInfo.json");
            add(dir / "SoundbanksInfo.xml");
        }
    }
    return files;
}

// Where a name starts in SoundbanksInfo and what ends it: JSON fields, XML
// attributes and elements.
struct NameMarker {
    std::string_view start;
    char end;
};
constexpr std::array<NameMarker, 4> kNameMarkers = {{
    {R"("Name": ")", '"'},
    {R"("ShortName": ")", '"'},
    {R"( Name=")", '"'},
    {"<ShortName>", '<'},
}};

// Adds every name of `file` as a hashname; returns how many were new.
std::size_t add_names_without_ids(wwiser::Names& names, const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("can't open the file");
    }
    std::size_t added = 0;
    std::string line;
    while (std::getline(in, line)) {
        for (const auto& marker : kNameMarkers) {
            const auto start = line.find(marker.start);
            if (start == std::string::npos) {
                continue;
            }
            const auto first = start + marker.start.size();
            const auto last = line.find(marker.end, first);
            if (last == std::string::npos) {
                continue;
            }
            const std::size_t before = names.size();
            names.add(std::nullopt, std::string_view(line).substr(first, last - first), {}, {},
                      wwiser::OnRepeat::Ignore);
            added += names.size() - before;
        }
    }
    return added;
}

void add_soundbanks_info_names(wwiser::Names& names, std::span<const wwiser::Root* const> banks,
                               std::span<const std::filesystem::path> package_folders,
                               const wwiser::Logger& logger) {
    for (const auto& file : soundbanks_info_files(banks, package_folders)) {
        try {
            const std::size_t added = add_names_without_ids(names, file);
            log(logger, wwiser::LogLevel::Info,
                std::format("names: {} names without ids in {}", added, wwiser::path_to_utf8(file)));
        } catch (const std::exception& e) {
            log(logger, wwiser::LogLevel::Error, std::format("names: {}: {}", wwiser::path_to_utf8(file), e.what()));
        }
    }
}

void add_base_names(wwiser::Names& names, const std::filesystem::path& file, const wwiser::Logger& logger) {
    try {
        const auto base = read_name_base(file);
        const std::size_t added = add_name_base(names, base);
        log(logger, wwiser::LogLevel::Info,
            std::format("names: {} of {} names from {}", added, base.names.size(), wwiser::path_to_utf8(file)));
        if (!base.rejected_lines.empty()) {
            log(logger, wwiser::LogLevel::Warning,
                std::format("names: {}: {} lines aren't valid names (the first is line {})",
                            wwiser::path_to_utf8(file.filename()), base.rejected_lines.size(),
                            base.rejected_lines.front()));
        }
    } catch (const std::exception& e) {
        log(logger, wwiser::LogLevel::Error, std::format("names: {}: {}", wwiser::path_to_utf8(file), e.what()));
    }
}

}  // namespace

std::optional<FileKind> file_kind(const std::filesystem::path& file) {
    const std::string extension = lower_extension(file);
    if (extension == ".bnk") {
        return FileKind::Bank;
    }
    if (extension == ".pck") {
        return FileKind::Package;
    }
    if (extension == ".wem" && media_id(file)) {
        return FileKind::Media;
    }
    return std::nullopt;
}

std::vector<InputFile> collect_inputs(std::span<const std::filesystem::path> paths) {
    std::vector<InputFile> inputs;
    for (const auto& path : paths) {
        if (std::filesystem::is_directory(path)) {
            add_folder(path, inputs);
        } else if (const auto kind = file_kind(path)) {
            inputs.push_back({path, path.parent_path(), *kind});
        }
    }
    return inputs;
}

LoadBatch load_inputs(std::span<const InputFile> inputs, const wwiser::Logger& logger) {
    LoadBatch batch;
    for (const InputFile& input : inputs) {
        try {
            load_input(input, batch, logger);
        } catch (const std::exception& e) {
            ++batch.failed;
            log(logger, wwiser::LogLevel::Error,
                std::format("{}: {}", wwiser::path_to_utf8(input.file.filename()), e.what()));
        }
    }
    return batch;
}

LoadBatch load_packed_banks(std::span<const PackedBankInput> inputs, const wwiser::Logger& logger) {
    LoadBatch batch;
    for (const PackedBankInput& input : inputs) {
        const auto& file = input.input.file;
        try {
            auto root = wwiser::parse_bank(input.bytes, wwiser::path_to_utf8(file.filename()),
                                           wwiser::path_to_utf8(file.parent_path()), bank_options(file), logger);
            batch.banks.push_back({input.input, std::move(root), input.slot});
        } catch (const std::exception& e) {
            ++batch.failed;
            log(logger, wwiser::LogLevel::Error, std::format("{}: {}", wwiser::path_to_utf8(file.filename()), e.what()));
        }
    }
    return batch;
}

std::shared_ptr<const wwiser::NameDb> load_name_db(const std::filesystem::path& file, const wwiser::Logger& logger) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(file, error)) {
        log(logger, wwiser::LogLevel::Info, std::format("names: no {}", wwiser::path_to_utf8(file)));
        return nullptr;
    }
    try {
        auto database = std::make_shared<const wwiser::NameDb>(wwiser::NameDb::load(file));
        log(logger, wwiser::LogLevel::Info,
            std::format("names: {} names in {}", database->size(), wwiser::path_to_utf8(file)));
        return database;
    } catch (const std::exception& e) {
        log(logger, wwiser::LogLevel::Error, std::format("names: {}: {}", wwiser::path_to_utf8(file), e.what()));
        return nullptr;
    }
}

std::shared_ptr<wwiser::Names> load_names(std::span<const wwiser::Root* const> banks, const NameSources& sources,
                                          const wwiser::Logger& logger) {
    auto names = std::make_shared<wwiser::Names>(logger);
    names->set_database(sources.database);
    names->load_for_banks(banks, sources.lists);
    add_soundbanks_info_names(*names, banks, sources.package_folders, logger);
    for (const auto& base : sources.bases) {
        add_base_names(*names, base, logger);
    }
    return names;
}

}  // namespace wq
