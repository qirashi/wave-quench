#include "core/event_reports.h"

#include "core/loader.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <optional>
#include <ranges>

namespace wq {
namespace {

namespace fs = std::filesystem;

bool is_file(const fs::path& file) {
    std::error_code error;
    return fs::is_regular_file(file, error);
}

// The bank's own report, else the SoundbanksInfo of its folder or the one
// above (the banks of a language lie in a subfolder).
std::optional<fs::path> report_of(const wwiser::Root& bank) {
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

void EventReports::add(std::span<const wwiser::Root* const> banks, const wwiser::Logger& logger) {
    for (const wwiser::Root* bank : banks) {
        if (const auto report = report_of(*bank)) {
            read(*report, logger);
        }
    }
}

void EventReports::read(const fs::path& report, const wwiser::Logger& logger) {
    if (!read_.insert(file_key(report)).second) {
        return;
    }
    try {
        for (auto& bank : wwiser::read_info_banks(report)) {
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
    } catch (const std::exception& e) {
        if (logger) {
            logger(wwiser::LogLevel::Warning, e.what());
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
