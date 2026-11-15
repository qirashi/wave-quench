#include "core/event_index.h"

#include "core/parallel.h"
#include "core/strings.h"

#include <wwiser/package.h>
#include <wwiser/parser.h>
#include <wwiser/soundbanks_info.h>

#include <algorithm>
#include <charconv>
#include <exception>
#include <format>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace wq {
namespace {

namespace fs = std::filesystem;

// The files of the folder that matter, from one walk over it.
struct FolderScan {
    std::vector<fs::path> shared;    // SoundbanksInfo, one per folder (.json before .xml)
    std::vector<fs::path> banks;     // .bnk
    std::vector<fs::path> packages;  // .pck
    std::unordered_set<std::string> files;  // file_key of every file, to look up reports
};

FolderScan scan(const fs::path& folder, std::stop_token stop) {
    FolderScan found;
    std::map<std::string, std::pair<fs::path, fs::path>> infos;  // folder key -> json, xml
    std::error_code error;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end;
         !error && it != end && !stop.stop_requested(); it.increment(error)) {
        if (!it->is_regular_file(error)) {
            continue;
        }
        const auto& file = it->path();
        found.files.insert(file_key(file));
        const auto name = lowercase(wwiser::path_to_utf8(file.filename()));
        const auto extension = lowercase(wwiser::path_to_utf8(file.extension()));
        if (name == "soundbanksinfo.json") {
            infos[file_key(file.parent_path())].first = file;
        } else if (name == "soundbanksinfo.xml") {
            infos[file_key(file.parent_path())].second = file;
        } else if (extension == ".bnk") {
            found.banks.push_back(file);
        } else if (extension == ".pck") {
            found.packages.push_back(file);
        }
    }
    for (const auto& [key, files] : infos) {
        found.shared.push_back(files.first.empty() ? files.second : files.first);
    }
    std::ranges::sort(found.banks);
    std::ranges::sort(found.packages);
    return found;
}

// A bank's own report: <bank>.json, else <bank>.xml.
std::optional<fs::path> own_report(const fs::path& bank, const FolderScan& found) {
    for (const auto* extension : {".json", ".xml"}) {
        auto report = fs::path(bank).replace_extension(extension);
        if (found.files.contains(file_key(report))) {
            return report;
        }
    }
    return std::nullopt;
}

struct Report {
    fs::path file;
    std::vector<wwiser::InfoBank> banks;
};

// On all cores; a report that can't be read is logged and left empty.
void read_reports(std::vector<Report>& reports, const wwiser::Logger& logger, std::stop_token stop) {
    parallel_for(
        reports.size(),
        [&](std::size_t i) {
            try {
                reports[i].banks = wwiser::read_info_banks(reports[i].file);
            } catch (const std::exception& e) {
                if (logger) {
                    logger(wwiser::LogLevel::Warning, e.what());
                }
            }
        },
        stop);
}

// "Russian(RU)\vo.bnk" next to the report.
fs::path bank_file(const fs::path& report, std::string path) {
    std::ranges::replace(path, '\\', '/');
    return (report.parent_path() / wwiser::utf8_to_path(path)).lexically_normal();
}

std::optional<std::uint32_t> parse_id(std::string_view text) {
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

bool below(const fs::path& file, const fs::path& folder) {
    const auto relative = file.lexically_relative(folder);
    return !relative.empty() && *relative.begin() != "..";
}

}  // namespace

EventIndex EventIndex::build(const fs::path& folder, const wwiser::Logger& logger, std::stop_token stop) {
    EventIndex index;
    index.folder_ = folder.lexically_normal();
    const auto found = scan(index.folder_, stop);

    std::vector<Report> reports;
    for (const auto& file : found.shared) {
        reports.push_back({file, {}});
    }
    read_reports(reports, logger, stop);
    std::unordered_set<std::string> listed;
    for (const auto& report : reports) {
        for (const auto& bank : report.banks) {
            listed.insert(file_key(bank_file(report.file, bank.path)));
        }
    }
    // the reports of the banks no SoundbanksInfo lists
    std::vector<Report> own;
    for (const auto& bank : found.banks) {
        if (!listed.contains(file_key(bank))) {
            if (auto report = own_report(bank, found)) {
                own.push_back({std::move(*report), {}});
            }
        }
    }
    read_reports(own, logger, stop);
    std::ranges::move(own, std::back_inserter(reports));
    index.reports_ = std::ranges::count_if(reports, [](const Report& report) { return !report.banks.empty(); });

    std::unordered_set<std::string> added;
    for (auto& report : reports) {
        for (auto& info : report.banks) {
            auto file = bank_file(report.file, info.path);
            if (info.path.empty() || !added.insert(file_key(file)).second) {
                continue;
            }
            const auto bank = index.banks_.size();
            index.banks_.push_back({std::move(info.name), std::move(info.language), info.id, file,
                                    {}, found.files.contains(file_key(file))});
            for (auto& event : info.events) {
                index.lower_names_.push_back(lowercase(event.name));
                index.events_.push_back({event.id, std::move(event.name), bank});
            }
        }
    }

    // banks the game keeps only in its packages
    if (std::ranges::any_of(index.banks_, [](const IndexedBank& bank) { return !bank.exists; })) {
        std::unordered_map<std::uint32_t, fs::path> packed;
        for (const auto& package : found.packages) {
            try {
                for (const auto& entry : wwiser::Package::read_entries(package)) {
                    if (entry.table == wwiser::PackageTable::Banks) {
                        packed.try_emplace(static_cast<std::uint32_t>(entry.id), package);
                    }
                }
            } catch (const std::exception& e) {
                if (logger) {
                    logger(wwiser::LogLevel::Warning, std::format("{}: {}", wwiser::path_to_utf8(package), e.what()));
                }
            }
        }
        for (auto& bank : index.banks_) {
            if (const auto it = packed.find(bank.id); !bank.exists && it != packed.end()) {
                bank.package = it->second;
            }
        }
    }
    return index;
}

std::vector<std::size_t> EventIndex::find(std::string_view text, std::size_t limit, bool absent) const {
    std::vector<std::size_t> hits;
    const auto id = parse_id(text);
    const auto needle = lowercase(text);
    for (std::size_t i = 0; i < events_.size() && hits.size() < limit; ++i) {
        if (!absent && !can_open(banks_[events_[i].bank])) {
            continue;
        }
        if ((id && events_[i].id == *id) || lower_names_[i].find(needle) != std::string::npos) {
            hits.push_back(i);
        }
    }
    return hits;
}

EventIndex::Opening EventIndex::opening(std::span<const std::size_t> events) const {
    Opening opening;
    std::set<std::size_t> banks;
    for (const auto event : events) {
        banks.insert(events_.at(event).bank);
    }
    std::unordered_set<std::string> packages;
    for (const auto index : banks) {
        const auto& bank = banks_[index];
        if (bank.exists) {
            opening.inputs.push_back({bank.file, folder_, FileKind::Bank, below(bank.file, folder_)});
        } else if (!bank.package.empty()) {
            if (packages.insert(file_key(bank.package)).second) {
                opening.inputs.push_back({bank.package, folder_, FileKind::Package, below(bank.package, folder_)});
            }
            opening.packed.push_back({bank.package, bank.id});
        } else {
            ++opening.missing;
        }
    }
    return opening;
}

std::vector<PackedBankInput> packed_inputs(const Workspace& workspace, std::span<const PackedBankRef> refs) {
    std::vector<PackedBankInput> inputs;
    for (const auto& ref : refs) {
        const auto key = file_key(ref.package);
        for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
            if (file_key(workspace.packages()[i].input.file) != key) {
                continue;
            }
            for (const auto& entry : workspace.packages()[i].package->entries(wwiser::PackageTable::Banks)) {
                if (entry.id != ref.bank) {
                    continue;
                }
                if (auto input = workspace.packed_bank_input(i, entry)) {
                    inputs.push_back(std::move(*input));
                }
            }
        }
    }
    return inputs;
}

}  // namespace wq
