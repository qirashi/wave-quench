#include "core/event_reports.h"

#include "core/loader.h"
#include "core/strings.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <filesystem>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>

namespace wq {
namespace {

namespace fs = std::filesystem;

bool is_file(const fs::path& file) {
    std::error_code error;
    return fs::is_regular_file(file, error);
}

std::string report_entry_key(std::string name) {
#ifdef _WIN32
    return lowercase(name);
#else
    return name;
#endif
}

// Per-folder cache of .json and .xml filenames so expect() avoids per-bank
// is_file() syscalls when opening games with tens of thousands of banks.
class ReportFiles {
public:
    std::optional<fs::path> find(const fs::path& folder, std::string_view filename) {
        const auto& files = files_in(folder);
        const auto it = files.find(report_entry_key(std::string(filename)));
        return it == files.end() ? std::nullopt : std::optional(folder / wwiser::utf8_to_path(it->second));
    }

    std::optional<fs::path> find_shared(const fs::path& folder) {
        for (const char* name : {"SoundbanksInfo.json", "SoundbanksInfo.xml"}) {
            if (auto found = find(folder, name)) {
                return found;
            }
        }
        return std::nullopt;
    }

    std::optional<fs::path> find_for_bank(const wwiser::Root& bank) {
        const auto folder = wwiser::utf8_to_path(bank.path());
        const auto stem = wwiser::path_to_utf8(wwiser::utf8_to_path(bank.filename()).stem());
        for (const char* extension : {".json", ".xml"}) {
            if (auto own = find(folder, stem + extension)) {
                return own;
            }
        }
        if (auto shared = find_shared(folder)) {
            return shared;
        }
        return find_shared(folder.parent_path());
    }

private:
    const std::unordered_map<std::string, std::string>& files_in(const fs::path& folder) {
        auto [it, inserted] = folders_.try_emplace(file_key(folder));
        if (inserted) {
            const auto target = folder.empty() ? fs::path(".") : folder;
            std::error_code error;
            for (fs::directory_iterator dir(target, fs::directory_options::skip_permission_denied, error), end;
                 !error && dir != end; dir.increment(error)) {
                std::error_code entry_error;
                if (!dir->is_regular_file(entry_error)) {
                    continue;
                }
                const auto ext = lowercase(wwiser::path_to_utf8(dir->path().extension()));
                if (ext == ".json" || ext == ".xml") {
                    auto name = wwiser::path_to_utf8(dir->path().filename());
                    auto key = report_entry_key(name);
                    it->second.try_emplace(std::move(key), std::move(name));
                }
            }
        }
        return it->second;
    }

    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> folders_;
};

}  // namespace

// The bank's own report, else the SoundbanksInfo of its folder or the one
// above (the banks of a language lie in a subfolder).
std::optional<fs::path> event_report_path(const wwiser::Root& bank) {
    const auto folder = wwiser::utf8_to_path(bank.path());
    const auto file = folder / wwiser::utf8_to_path(bank.filename());
    for (const auto* extension : {".json", ".xml"}) {
        auto own = fs::path(file).replace_extension(extension);
        if (is_file(own)) {
            return own;
        }
    }
    if (auto shared = soundbanks_info(folder)) {
        return shared;
    }
    return soundbanks_info(folder.parent_path());
}

namespace {

void add_media(const wwiser::InfoSwitchNode& node, std::vector<std::uint32_t>& media) {
    for (const auto id : node.media) {
        if (std::ranges::find(media, id) == media.end()) {
            media.push_back(id);
        }
    }
    for (const auto& child : node.children) {
        add_media(child, media);
    }
}

}  // namespace

bool report_duration_differs(const wwiser::InfoDuration& report, double seconds, bool loops) {
    using wwiser::InfoDurationType;
    if (report.type == InfoDurationType::Infinite) {
        return !loops;
    }
    if (loops) {
        return report.type == InfoDurationType::OneShot;
    }
    constexpr double tolerance = 0.05;  // seconds; report values can be rounded
    if (!std::isfinite(seconds) || seconds <= 0 || (report.min && report.max && *report.min > *report.max)) {
        return false;
    }
    return (report.min && *report.min >= 0 && seconds + tolerance < *report.min) ||
           (report.max && *report.max >= 0 && seconds - tolerance > *report.max);
}

void EventReports::add(std::span<const wwiser::Root* const> banks, const wwiser::Logger& logger) {
    expect(banks);
    add_expected(logger);
}

void EventReports::expect(std::span<const wwiser::Root* const> banks) {
    expected_.clear();  // what a load that failed midway left
    expected_keys_.clear();
    ReportFiles files;
    for (const wwiser::Root* bank : banks) {
        if (auto report = files.find_for_bank(*bank)) {
            auto key = file_key(*report);
            if (!read_.contains(key) && expected_keys_.emplace(std::move(key), expected_.size()).second) {
                expected_.push_back({std::move(*report), std::nullopt, {}});
            }
        }
    }
}

void EventReports::take(const fs::path& file, std::string_view text) {
    const auto found = expected_keys_.find(file_key(file));
    if (found == expected_keys_.end()) {
        return;
    }
    Expected& report = expected_[found->second];
    if (report.banks || !report.error.empty()) {
        return;
    }
    try {
        report.banks = wwiser::read_info_banks(report.file, text);
    } catch (const std::exception& e) {
        report.error = e.what();
    }
}

void EventReports::add_expected(const wwiser::Logger& logger) {
    for (Expected& report : expected_) {
        read_.insert(file_key(report.file));  // also on error: a broken report is read once
        try {
            if (!report.banks && report.error.empty()) {
                report.banks = wwiser::read_info_banks(report.file);
            }
        } catch (const std::exception& e) {
            report.error = e.what();
        }
        if (report.banks) {
            merge(std::move(*report.banks));
        } else if (logger) {
            logger(wwiser::LogLevel::Warning, report.error);
        }
    }
    expected_.clear();
    expected_keys_.clear();
}

void EventReports::merge(std::vector<wwiser::InfoBank> banks) {
    for (auto& bank : banks) {
        for (auto& event : bank.events) {
            if (event.switches.empty() && !event.duration) {
                continue;
            }
            // The first report with the event keeps it: its bank's own.
            auto& kept = events_[event.id];
            if (kept.switches.empty()) {
                kept.switches = std::move(event.switches);
            }
            if (!kept.duration) {
                kept.duration = event.duration;
            }
        }
    }
}

std::span<const wwiser::InfoSwitchNode> EventReports::switches(std::uint32_t event) const {
    const auto it = events_.find(event);
    return it == events_.end() ? std::span<const wwiser::InfoSwitchNode>() : it->second.switches;
}

std::optional<wwiser::InfoDuration> EventReports::duration(std::uint32_t event) const {
    const auto it = events_.find(event);
    return it == events_.end() ? std::nullopt : it->second.duration;
}

std::string switch_node_label(const wwiser::InfoSwitchNode& node) {
    if (!node.value) {
        return node.guid;
    }
    return node.value->group.empty() ? node.value->name : node.value->group + ": " + node.value->name;
}

std::vector<std::uint32_t> switch_node_media(const wwiser::InfoSwitchNode& node) {
    std::vector<std::uint32_t> media;
    add_media(node, media);
    return media;
}

}  // namespace wq
