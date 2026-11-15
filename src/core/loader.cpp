#include "core/loader.h"

#include "core/files.h"
#include "core/name_bases.h"
#include "core/parallel.h"
#include "core/strings.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <charconv>
#include <array>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>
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

// A logger that several threads can call at once.
wwiser::Logger serialized(const wwiser::Logger& logger) {
    if (!logger) {
        return {};
    }
    auto mutex = std::make_shared<std::mutex>();
    return [logger, mutex](wwiser::LogLevel level, std::string_view message) {
        const std::scoped_lock lock(*mutex);
        logger(level, message);
    };
}

void append(LoadBatch& batch, LoadBatch part) {
    std::ranges::move(part.banks, std::back_inserter(batch.banks));
    std::ranges::move(part.packages, std::back_inserter(batch.packages));
    std::ranges::move(part.media, std::back_inserter(batch.media));
    batch.failed += part.failed;
}

const std::filesystem::path& file_of(const InputFile& input) {
    return input.file;
}

const std::filesystem::path& file_of(const PackedBankInput& input) {
    return input.input.file;
}

// load(input, batch, logger) for every input on all cores; the batches are
// joined in the order of the inputs.
template <class Input, class Load>
LoadBatch load_all(std::span<const Input> inputs, const Load& load, const wwiser::Logger& logger) {
    const auto safe_logger = serialized(logger);
    std::vector<LoadBatch> parts(inputs.size());
    parallel_for(inputs.size(), [&](std::size_t i) {
        try {
            load(inputs[i], parts[i], safe_logger);
        } catch (const std::exception& e) {
            parts[i] = {};
            parts[i].failed = 1;
            log(safe_logger, wwiser::LogLevel::Error,
                std::format("{}: {}", wwiser::path_to_utf8(file_of(inputs[i]).filename()), e.what()));
        }
    });
    LoadBatch batch;
    for (auto& part : parts) {
        append(batch, std::move(part));
    }
    return batch;
}

void load_input(const InputFile& input, LoadBatch& batch, const wwiser::Logger& logger) {
    switch (input.kind) {
        case FileKind::Bank:
            batch.banks.push_back({input, wwiser::parse_bank_file(input.file, bank_options(input.file), logger)});
            break;
        case FileKind::Package:
            batch.packages.push_back(
                {input, std::make_unique<wwiser::Package>(wwiser::Package::open(input.file))});
            break;
        case FileKind::Media:
            batch.media.push_back({input, media_id(input.file).value_or(0), std::filesystem::file_size(input.file)});
            break;
    }
}

// Big games have hundreds of MB of SoundbanksInfo: its .xml names what its
// .json does and reads twice as slow. SoundbanksInfo is read even next to
// the banks with a report of their own: only it names the states and game
// parameters of the whole game.
constexpr wwiser::CompanionFiles kCompanionFiles{.json_over_xml = true};

bool is_file(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::is_regular_file(file, error);
}

// SoundbanksInfo.json of a folder, else its .xml.
std::optional<std::filesystem::path> soundbanks_info(const std::filesystem::path& folder) {
    for (const char* name : {"SoundbanksInfo.json", "SoundbanksInfo.xml"}) {
        if (is_file(folder / name)) {
            return folder / name;
        }
    }
    return std::nullopt;
}

// SoundbanksInfo in the folders of the banks and packages and one level up
// (the banks of a language lie in a subfolder), each file once.
std::vector<std::filesystem::path> soundbanks_info_files(std::span<const wwiser::Root* const> banks,
                                                         std::span<const std::filesystem::path> package_folders) {
    std::vector<std::filesystem::path> folders;
    for (const wwiser::Root* bank : banks) {
        folders.push_back(wwiser::utf8_to_path(bank->path()));
    }
    folders.insert(folders.end(), package_folders.begin(), package_folders.end());
    std::vector<std::filesystem::path> files;
    std::vector<std::string> keys;
    for (const auto& folder : folders) {
        for (const auto& dir : {folder, folder.parent_path()}) {
            const auto file = soundbanks_info(dir);
            if (file && std::ranges::find(keys, file_key(*file)) == keys.end()) {
                keys.push_back(file_key(*file));
                files.push_back(*file);
            }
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

// The files of `scanned` are skipped, the others are added to it.
void add_soundbanks_info_names(wwiser::Names& names, std::span<const wwiser::Root* const> banks,
                               std::span<const std::filesystem::path> package_folders,
                               std::vector<std::string>& scanned, const wwiser::Logger& logger) {
    for (const auto& file : soundbanks_info_files(banks, package_folders)) {
        const auto key = file_key(file);
        if (std::ranges::find(scanned, key) != scanned.end()) {
            continue;
        }
        scanned.push_back(key);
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

// The names of `banks` added to `set`: their companion files, the lists and
// SoundbanksInfo for names without ids.
void add_bank_names(NameSet& set, std::span<const wwiser::Root* const> banks, const NameSources& sources,
                    const wwiser::Logger& logger) {
    set.names->load_for_banks(banks, sources.lists, kCompanionFiles);
    add_soundbanks_info_names(*set.names, banks, sources.package_folders, set.scanned, logger);
}

}  // namespace

std::string file_key(const std::filesystem::path& file) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(file, error);
    auto normal = (error ? file : absolute).lexically_normal();
    const std::string key = wwiser::path_to_utf8(normal.make_preferred());
#ifdef _WIN32
    return lowercase(key);  // Windows paths ignore case
#else
    return key;
#endif
}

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
    return load_all(inputs, load_input, logger);
}

LoadBatch load_packed_banks(std::span<const PackedBankInput> inputs, const wwiser::Logger& logger) {
    const auto load = [](const PackedBankInput& input, LoadBatch& batch, const wwiser::Logger& safe_logger) {
        const auto& file = input.input.file;
        auto root = wwiser::parse_bank(input.bytes, wwiser::path_to_utf8(file.filename()),
                                       wwiser::path_to_utf8(file.parent_path()), bank_options(file), safe_logger);
        batch.banks.push_back({input.input, std::move(root), input.slot});
    };
    return load_all(inputs, load, logger);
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

NameSet load_names(std::span<const wwiser::Root* const> banks, const NameSources& sources,
                   const wwiser::Logger& logger) {
    NameSet set{std::make_shared<wwiser::Names>(logger), {}};
    set.names->set_database(sources.database);
    set.names->set_unescape_json(true);  // file paths as the .xml has them
    add_bank_names(set, banks, sources, logger);
    for (const auto& base : sources.bases) {
        add_base_names(*set.names, base, logger);
    }
    return set;
}

NameSet NameSet::copy() const {
    return {names ? std::make_shared<wwiser::Names>(*names) : nullptr, scanned};
}

void add_names(NameSet& set, std::span<const wwiser::Root* const> added, const NameSources& sources,
               const wwiser::Logger& logger) {
    add_bank_names(set, added, sources, logger);
}

}  // namespace wq
