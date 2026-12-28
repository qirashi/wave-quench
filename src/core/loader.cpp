#include "core/loader.h"

#include "core/files.h"
#include "core/language_paths.h"
#include "core/name_bases.h"
#include "core/parallel.h"
#include "core/strings.h"

#include <wwiser/errors.h>
#include <wwiser/fnv.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>
#include <wwiser/soundbanks_info.h>

#include <algorithm>
#include <charconv>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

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
    namespace fs = std::filesystem;
    std::vector<InputFile> found;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied), end; it != end;
         ++it) {
        const auto& entry = *it;
        std::error_code error;
        if (entry.is_symlink(error)) {
            it.disable_recursion_pending();
        }
        if (!entry.is_regular_file(error)) {
            continue;
        }
        if (const auto kind = file_kind(entry.path())) {
            std::optional<std::uint64_t> size;
            if (*kind == FileKind::Media) {
                std::error_code size_error;
                const auto found_size = entry.file_size(size_error);
                if (!size_error) {
                    size = static_cast<std::uint64_t>(found_size);
                }
            }
            found.push_back({entry.path(), folder, *kind, true, size});
        }
    }
    std::ranges::sort(found, {}, &InputFile::file);
    inputs.insert(inputs.end(), found.begin(), found.end());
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
    std::ranges::move(part.failures, std::back_inserter(batch.failures));
}

bool is_file(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::is_regular_file(file, error);
}

LoadFailure load_failure(const InputFile& input, const char* reason) {
    return {input, std::nullopt, reason};
}

LoadFailure load_failure(const PackedBankInput& input, const char* reason) {
    return {input.input, input.slot, reason};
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
            auto failure = load_failure(inputs[i], e.what());
            failure.needs_xorpad = dynamic_cast<const wwiser::XorpadError*>(&e) != nullptr;
            log(safe_logger, wwiser::LogLevel::Error,
                std::format("{}: {}", wwiser::path_to_utf8(failure.input.file.filename()), failure.reason));
            parts[i] = {};
            parts[i].failures.push_back(std::move(failure));
        }
    });
    LoadBatch batch;
    for (auto& part : parts) {
        append(batch, std::move(part));
    }
    return batch;
}

void load_input(const InputFile& input, LoadBatch& batch, const wwiser::Logger& logger,
                const wwiser::ParseOptions& options) {
    switch (input.kind) {
        case FileKind::Bank:
            batch.banks.push_back({input, wwiser::parse_bank_file(input.file, options, logger)});
            break;
        case FileKind::Package:
            batch.packages.push_back({input, std::make_unique<wwiser::Package>(wwiser::Package::open(input.file))});
            break;
        case FileKind::Media:
            batch.media.push_back(
                {input, media_id(input.file).value_or(0), input.size ? *input.size : std::filesystem::file_size(input.file)});
            break;
    }
}

// Prefer JSON for names. If both formats are available, XML can supply
// missing object paths. Shared reports also cover states and game parameters.
constexpr wwiser::CompanionFiles kCompanionFiles{.json_over_xml = true};

// The folders of the banks and packages and one level up (localized banks
// lie in subfolders), in lookup order.
std::vector<std::filesystem::path> report_folders(std::span<const wwiser::Root* const> banks,
                                                  std::span<const std::filesystem::path> package_folders) {
    std::vector<std::filesystem::path> folders;
    std::unordered_set<std::string> seen;
    const auto add_folder = [&](const std::filesystem::path& folder) {
        for (const auto& dir : {folder, folder.parent_path()}) {
            if (seen.insert(file_key(dir)).second) {
                folders.push_back(dir);
            }
        }
    };
    for (const wwiser::Root* bank : banks) {
        add_folder(wwiser::utf8_to_path(bank->path()));
    }
    std::ranges::for_each(package_folders, add_folder);
    return folders;
}

void add_report_names(wwiser::Names& names, const std::filesystem::path& folder) {
    if (const auto file = soundbanks_info(folder)) {
        if (lower_extension(*file) == ".json") {
            names.load_soundbanks_json(*file);
            names.load_soundbanks_xml_paths(folder / "SoundbanksInfo.xml");
        } else {
            names.load_soundbanks_xml(*file);
        }
    }
    names.load_plugin_info(folder / "PluginInfo.json");
    names.load_plugin_info(folder / "PluginInfo.xml");
}

void add_base_names(wwiser::Names& names, const std::filesystem::path& file, const wwiser::Logger& logger) {
    try {
        const auto base = read_name_base(file);
        const std::size_t added = add_name_base(names, base);
        log(logger, wwiser::LogLevel::Info,
            std::format("names: {} of {} names from {}", added, base.size(), wwiser::path_to_utf8(file)));
        if (!base.rejected_lines.empty()) {
            log(logger, wwiser::LogLevel::Warning,
                std::format("names: {}: {} lines aren't valid names (the first is line {})",
                            wwiser::path_to_utf8(file.filename()), base.rejected_lines.size(),
                            base.rejected_lines.front()));
        }
        if (!base.unknown_tag_lines.empty()) {
            log(logger, wwiser::LogLevel::Warning,
                std::format("names: {}: {} lines with unknown tags skipped (the first is line {})",
                            wwiser::path_to_utf8(file.filename()), base.unknown_tag_lines.size(),
                            base.unknown_tag_lines.front()));
        }
        if (!base.unknown_section_lines.empty()) {
            log(logger, wwiser::LogLevel::Warning,
                std::format("names: {}: {} lines with unknown sections read as ungrouped (the first is line {})",
                            wwiser::path_to_utf8(file.filename()), base.unknown_section_lines.size(),
                            base.unknown_section_lines.front()));
        }
    } catch (const std::exception& e) {
        log(logger, wwiser::LogLevel::Error, std::format("names: {}: {}", wwiser::path_to_utf8(file), e.what()));
    }
}

// The names of `banks` added to `set`: their companion files, the lists and
// SoundbanksInfo of the folders above them and of the packages.
void add_bank_names(NameSet& set, std::span<const wwiser::Root* const> banks, const NameSources& sources) {
    set.names->load_for_banks(banks, sources.lists, kCompanionFiles);
    for (const auto& folder : report_folders(banks, sources.package_folders)) {
        add_report_names(*set.names, folder);
    }
}

// The names, then the event reports: the reports the name files include
// are taken from them, not read again (a big game's SoundbanksInfo is
// hundreds of MB, an Unreal game has a report for each bank).
void add_names_and_reports(NameSet& set, std::span<const wwiser::Root* const> banks, const NameSources& sources,
                           const wwiser::Logger& logger) {
    if (!sources.reports) {
        add_bank_names(set, banks, sources);
        return;
    }
    set.reports->expect(banks);
    struct HookScope {
        wwiser::Names& names;
        ~HookScope() { names.set_text_hook({}); }
    } scope{*set.names};
    set.names->set_text_hook([&reports = *set.reports](const std::filesystem::path& file, std::string_view text) {
        reports.take(file, text);
    });
    add_bank_names(set, banks, sources);
    set.reports->add_expected(logger);
}

}  // namespace

std::optional<std::vector<std::uint8_t>> find_xorpad(const std::filesystem::path& folder,
                                                    std::filesystem::path* source, bool search_parent) {
    if (folder.empty()) {
        return {};
    }
    std::error_code error;
    const auto absolute = std::filesystem::absolute(folder, error);
    auto opened = (error ? folder : absolute).lexically_normal();
    if (!opened.has_filename() && opened.has_relative_path()) {
        opened = opened.parent_path();
    }
    const auto parent = opened.parent_path();
    for (const auto& dir : {opened, !search_parent || opened == parent ? std::filesystem::path{} : parent}) {
        if (dir.empty()) {
            continue;
        }
        const auto file = dir / "xorpad.bin";
        if (is_file(file)) {
            try {
                if (auto key = read_bytes(file); !key.empty()) {
                    if (source) {
                        *source = file;
                    }
                    return key;
                }
            } catch (const std::runtime_error&) {
                // Try the other location if the file cannot be read.
            }
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> soundbanks_info(const std::filesystem::path& folder) {
    for (const char* name : {"SoundbanksInfo.json", "SoundbanksInfo.xml"}) {
        if (is_file(folder / name)) {
            return folder / name;
        }
    }
    return std::nullopt;
}

std::string file_key(const std::filesystem::path& file) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(file, error);
    auto normal = (error ? file : absolute).lexically_normal();
    const std::string key = wwiser::path_to_utf8(normal.make_preferred());
    return lowercase(key);  // keep Windows/Linux project and report lookups consistent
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

LoadBatch load_inputs(std::span<const InputFile> inputs, const wwiser::Logger& logger,
                      const wwiser::ParseOptions& options) {
    const auto load = [&](const InputFile& input, LoadBatch& batch, const wwiser::Logger& safe_logger) {
        load_input(input, batch, safe_logger, options);
    };
    return load_all(inputs, load, logger);
}

LoadBatch load_packed_banks(std::span<const PackedBankInput> inputs, const wwiser::Logger& logger,
                            const wwiser::ParseOptions& options) {
    const auto load = [&](const PackedBankInput& input, LoadBatch& batch, const wwiser::Logger& safe_logger) {
        const auto& file = input.input.file;
        auto root = wwiser::parse_bank(input.package.get().bytes(input.entry), wwiser::path_to_utf8(file.filename()),
                                       wwiser::path_to_utf8(file.parent_path()), options, safe_logger);
        batch.banks.push_back({input.input, std::move(root), input.slot});
    };
    return load_all(inputs, load, logger);
}

namespace {

struct BankIdentity {
    std::uint32_t id = 0;
    std::string language;

    void add(const BankIdentity& other) {
        if (id != 0 && other.id != 0 && id != other.id) {
            return;  // the reports describe different banks
        }
        if (id == 0) {
            id = other.id;
        }
        if (language.empty()) {
            language = other.language;
        }
    }

    bool complete() const noexcept { return id != 0 && !language.empty(); }
};

std::vector<wwiser::InfoBank> recovery_report(const std::filesystem::path& file) {
    try {
        return wwiser::read_info_banks(file);
    } catch (const wwiser::ReaderError&) {
        return {};  // the report supplies optional plaintext hints
    }
}

BankIdentity own_bank_identity(const std::filesystem::path& file, std::string_view stem) {
    for (const char* extension : {".json", ".xml"}) {
        auto report = file;
        report.replace_extension(extension);
        if (is_file(report)) {
            const auto banks = recovery_report(report);
            const auto info =
                std::ranges::find_if(banks, [&](const wwiser::InfoBank& bank) { return lowercase(bank.name) == stem; });
            if (info != banks.end()) {
                return {info->id, info->language};
            }
            if (banks.size() == 1) {
                return {banks.front().id, banks.front().language};
            }
        }
    }
    return {};
}

// Shared reports may list many banks with the same name in different languages.
// Match their paths, and read each folder's report only once per recovery.
class RecoveryReports {
public:
    BankIdentity identity(const InputFile& input, std::string_view stem) {
        auto identity = own_bank_identity(input.file, stem);
        const auto path = file_key(input.file);
        const auto folder = input.file.parent_path();
        for (const auto& dir : {folder, folder.parent_path(), input.base}) {
            if (identity.complete()) {
                break;
            }
            if (dir.empty()) {
                continue;
            }
            const auto& banks = banks_in(dir);
            if (const auto bank = banks.find(path); bank != banks.end()) {
                identity.add(bank->second);
            }
        }
        return identity;
    }

private:
    using BankIdentities = std::unordered_map<std::string, BankIdentity>;

    const BankIdentities& banks_in(const std::filesystem::path& folder) {
        auto [found, inserted] = folders_.try_emplace(file_key(folder));
        if (inserted) {
            if (const auto file = soundbanks_info(folder)) {
                for (auto& bank : recovery_report(*file)) {
                    if (!bank.path.empty()) {
                        std::ranges::replace(bank.path, '\\', '/');
                        const auto path = folder / wwiser::utf8_to_path(bank.path);
                        found->second.try_emplace(file_key(path), BankIdentity{bank.id, std::move(bank.language)});
                    }
                }
            }
        }
        return found->second;
    }

    std::unordered_map<std::string, BankIdentities> folders_;
};

wwiser::XorpadHints recovery_hints(const InputFile& file, const BankIdentity& identity, std::string_view stem,
                                   std::optional<std::uint32_t> version) {
    const auto id = identity.id != 0 ? identity.id : media_id(file.file).value_or(wwiser::fnv::hash(stem));
    return {
        .bank_id = static_cast<std::uint32_t>(id),
        .language_hash = wwiser::fnv::hash(identity.language.empty() ? std::string_view("sfx") : identity.language),
        .version = version,
    };
}

struct RecoveryBank {
    const InputFile* input;
    wwiser::XorpadHints hints;
    std::string folder;
    bool has_language;
};

struct LockedBankHeader {
    bool big_endian;
    std::uint32_t version;
    std::uint32_t bank;
    std::uint32_t language;
    std::uint32_t flags;
};

std::optional<LockedBankHeader> locked_bank_header(const std::filesystem::path& file) {
    // Read only the BKHD tag, size and the four encrypted words.
    constexpr auto tag = wwiser::FourCC::from("BKHD");
    constexpr std::uint32_t header_words_size = 4 * sizeof(std::uint32_t);
    std::vector<std::uint8_t> data(8 + header_words_size);
    std::ifstream in(file, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(data.data()), data.size())) {
        return std::nullopt;
    }
    wwiser::Reader reader(std::move(data));
    if (reader.fourcc() != tag) {
        return std::nullopt;
    }
    reader.guess_endian32(reader.position());
    const auto size = reader.u32();
    const auto version = reader.u32();
    if (size < header_words_size || (version & 0x0FFFF000u) == 0) {
        return std::nullopt;
    }
    return LockedBankHeader{reader.big_endian(), version, reader.u32(), reader.u32(), reader.u32()};
}

constexpr std::uint32_t first_hashed_language_version = 123;

struct FolderXorpadSource {
    const RecoveryBank* bank;
    std::uint32_t language;
};

struct FolderXorpadKey {
    bool big_endian;
    std::uint32_t encrypted_version;
    std::uint32_t bank_key;
    std::uint32_t language_key;
    std::uint32_t encrypted_flags;

    auto operator<=>(const FolderXorpadKey&) const = default;
};

bool parses_with_xorpad(const FolderXorpadSource& source, const wwiser::XorpadCandidate& candidate) {
    try {
        const wwiser::ParseOptions options{.xorpad = candidate.key, .search_xorpad = false};
        const auto root = wwiser::parse_bank_file(source.bank->input->file, options);
        return root->version() == candidate.version && root->id() == source.bank->hints.bank_id &&
               root->lang() == source.language && root->error_count() == 0 && root->children().size() > 1;
    } catch (const wwiser::Error&) {
        return false;
    }
}

std::vector<wwiser::XorpadCandidate> confirm_folder_xorpad(std::span<const FolderXorpadSource> sources) {
    std::vector<wwiser::XorpadCandidate> confirmed;
    std::unordered_set<std::uint32_t> checked_versions;
    for (std::size_t index = 0; index + 1 < sources.size(); ++index) {
        const auto& source = sources[index];
        auto hints = source.bank->hints;
        hints.language_hash = source.language;
        for (auto& candidate : wwiser::recover_xorpad(source.bank->input->file, hints)) {
            if (candidate.version < first_hashed_language_version ||
                !checked_versions.insert(candidate.version).second) {
                continue;
            }
            // This group's sources imply the same key for the same Wwise version.
            bool another_folder = false;
            bool another_language = false;
            for (const auto& other : sources.subspan(index + 1)) {
                const bool different_folder = other.bank->folder != source.bank->folder;
                const bool different_language = other.language != source.language;
                if (((different_folder && !another_folder) || (different_language && !another_language)) &&
                    parses_with_xorpad(other, candidate)) {
                    another_folder |= different_folder;
                    another_language |= different_language;
                    if (another_folder && another_language) {
                        confirmed.push_back(std::move(candidate));
                        break;
                    }
                }
            }
        }
        if (!confirmed.empty()) {
            return confirmed;
        }
    }
    return confirmed;
}

std::vector<wwiser::XorpadCandidate> recover_folder_xorpad(std::span<const RecoveryBank> banks,
                                                           std::optional<std::uint32_t> version) {
    if (banks.size() < 2 || (version && *version < first_hashed_language_version)) {
        return {};
    }
    using Sources = std::vector<FolderXorpadSource>;
    std::map<FolderXorpadKey, Sources> groups;
    std::map<std::pair<std::string, std::filesystem::path>, std::vector<std::uint32_t>> folder_languages;
    for (const auto& bank : banks) {
        if (bank.has_language) {
            continue;
        }
        const auto header = locked_bank_header(bank.input->file);
        if (!header) {
            continue;
        }
        const auto& file = bank.input->file;
        const auto& base = bank.input->base;
        auto [entry, inserted] = folder_languages.try_emplace(std::pair{bank.folder, base});
        auto& languages = entry->second;
        if (inserted) {
            const auto add = [&](std::string_view name) {
                languages.push_back(wwiser::fnv::hash(name));
                return false;
            };
            language_folder(file, base, add);
            language_folder_suffix(file, base, add);
            std::ranges::sort(languages);
            languages.erase(std::ranges::unique(languages).begin(), languages.end());
        }
        for (const auto language : languages) {
            const FolderXorpadKey key{header->big_endian, header->version, header->bank ^ bank.hints.bank_id,
                                      header->language ^ language, header->flags};
            groups[key].push_back({&bank, language});
        }
    }
    std::multimap<std::size_t, const Sources*, std::greater<>> ranked;
    for (const auto& [key, sources] : groups) {
        if (sources.size() < 2 || std::ranges::none_of(sources, [&](const auto& source) {
                return source.bank->folder != sources.front().bank->folder;
            })) {
            continue;
        }
        std::unordered_set<std::uint32_t> languages;
        for (const auto& source : sources) {
            languages.insert(source.language);
        }
        if (languages.size() >= 2) {
            ranked.emplace(languages.size(), &sources);
        }
    }
    std::vector<wwiser::XorpadCandidate> best;
    std::size_t best_support = 0;
    for (const auto& [support, sources] : ranked) {
        if (support < best_support) {
            break;
        }
        if (auto candidates = confirm_folder_xorpad(*sources); !candidates.empty()) {
            if (!best.empty()) {
                return {};  // two equally supported keys passed validation
            }
            best = std::move(candidates);
            best_support = support;
        }
    }
    return best;
}

std::vector<wwiser::XorpadCandidate> recover_packed_xorpad(const PackedBankInput& bank,
                                                           std::optional<std::uint32_t> version) {
    if (bank.entry.id > UINT32_MAX) {
        return {};
    }
    const auto& package = bank.package.get();
    const auto language = package.languages().find(bank.entry.language_id);
    const wwiser::XorpadHints hints{
        .bank_id = static_cast<std::uint32_t>(bank.entry.id),
        .language_hash = wwiser::fnv::hash(language == package.languages().end() ? "sfx" : language->second),
        .language_id = bank.entry.language_id,
        .version = version,
    };
    try {
        return wwiser::recover_xorpad(package.bytes(bank.entry), hints);
    } catch (const wwiser::ReaderError&) {
        return {};  // another source may be readable
    }
}

}  // namespace

std::vector<wwiser::XorpadCandidate> recover_xorpad(std::span<const InputFile> files,
                                                    std::span<const PackedBankInput> packed,
                                                    std::optional<std::uint32_t> version) {
    RecoveryReports reports;
    // Init.bnk has the conventional Init ID and SFX language. Other banks
    // may share the same filename across languages, so an SFX guess is weaker.
    for (const auto& file : files) {
        if (file.kind == FileKind::Bank && lowercase(wwiser::path_to_utf8(file.file.stem())) == "init") {
            const auto hints = recovery_hints(file, reports.identity(file, "init"), "init", version);
            if (auto candidates = wwiser::recover_xorpad(file.file, hints); !candidates.empty()) {
                return candidates;
            }
        }
    }

    std::vector<RecoveryBank> fallback;
    for (const auto& file : files) {
        if (file.kind != FileKind::Bank) {
            continue;
        }
        const auto stem = lowercase(wwiser::path_to_utf8(file.file.stem()));
        if (stem == "init") {
            continue;  // already tried
        }
        const auto identity = reports.identity(file, stem);
        const auto hints = recovery_hints(file, identity, stem, version);
        if (identity.complete()) {
            if (auto candidates = wwiser::recover_xorpad(file.file, hints); !candidates.empty()) {
                return candidates;
            }
        } else {
            fallback.push_back({&file, hints, file_key(file.file.parent_path()), !identity.language.empty()});
        }
    }

    for (const auto& bank : packed) {
        const auto& languages = bank.package.get().languages();
        if (languages.contains(bank.entry.language_id)) {
            if (auto candidates = recover_packed_xorpad(bank, version); !candidates.empty()) {
                return candidates;
            }
        }
    }
    if (auto candidates = recover_folder_xorpad(fallback, version); !candidates.empty()) {
        return candidates;
    }
    for (const auto& bank : fallback) {
        if (auto candidates = wwiser::recover_xorpad(bank.input->file, bank.hints); !candidates.empty()) {
            return candidates;
        }
    }
    for (const auto& bank : packed) {
        if (!bank.package.get().languages().contains(bank.entry.language_id)) {
            if (auto candidates = recover_packed_xorpad(bank, version); !candidates.empty()) {
                return candidates;
            }
        }
    }
    return {};
}

NameSet load_names(std::span<const wwiser::Root* const> banks, const NameSources& sources,
                   const wwiser::Logger& logger) {
    NameSet set{std::make_shared<wwiser::Names>(logger), std::make_shared<EventReports>()};
    set.names->set_unescape_json(true);  // file paths as the .xml has them
    add_names_and_reports(set, banks, sources, logger);
    for (const auto& base : sources.bases) {
        add_base_names(*set.names, base, logger);
    }
    return set;
}

NameSet NameSet::copy() const {
    return {names ? std::make_shared<wwiser::Names>(*names) : nullptr,
            reports ? std::make_shared<EventReports>(*reports) : nullptr};
}

void add_names(NameSet& set, std::span<const wwiser::Root* const> added, const NameSources& sources,
               const wwiser::Logger& logger) {
    if (!set.reports) {
        set.reports = std::make_shared<EventReports>();
    }
    add_names_and_reports(set, added, sources, logger);
}

}  // namespace wq
