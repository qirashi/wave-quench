#pragma once

#include <wwiser/log.h>
#include <wwiser/node.h>
#include <wwiser/soundbanks_info.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// What the Wwise reports say of the events: a bank's own <bank>.json/.xml,
// else the SoundbanksInfo next to it or one folder up.
// - How long each plays (DurationType, DurationMin, DurationMax), as Wwise
//   works it out from its sounds: Wwise 2015 and later (Atomic Heart); the
//   reports of Tanks Blitz don't have it.
// - What each Switch or State value plays (SwitchContainers): Wwise 2019 and
//   later. The banks say the same through their switch containers; the report
//   names the values and lists the .wem directly.

namespace wq {

class EventReports {
public:
    // Reads the reports of `banks` not read before. A report that can't be
    // read is logged and skipped.
    void add(std::span<const wwiser::Root* const> banks, const wwiser::Logger& logger);

    // The values of an event, empty when no report has them.
    std::span<const wwiser::InfoSwitchNode> switches(std::uint32_t event) const;

    std::optional<wwiser::InfoDuration> duration(std::uint32_t event) const;

private:
    struct Event {
        std::vector<wwiser::InfoSwitchNode> switches;
        std::optional<wwiser::InfoDuration> duration;
    };

    void read(const std::filesystem::path& report, const wwiser::Logger& logger);

    std::unordered_map<std::uint32_t, Event> events_;
    std::unordered_set<std::string> read_;  // file_key of the reports read
};

// "Group: value" of a node, or its GUID when the report doesn't list it.
std::string switch_node_label(const wwiser::InfoSwitchNode& node);

// Every .wem of a node and the nodes under it, each once.
std::vector<std::uint32_t> switch_node_media(const wwiser::InfoSwitchNode& node);

}  // namespace wq
