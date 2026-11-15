#pragma once

#include "core/loader.h"
#include "core/workspace.h"

#include <wwiser/log.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

// The events of a game folder by its SoundbanksInfo reports, without loading
// the banks: which banks to open for an event. A game of 2000 banks has one
// report for all of them, read in seconds, where loading the banks takes
// minutes and gigabytes.

namespace wq {

struct IndexedBank {
    std::string name;      // "AB_Car"
    std::string language;  // "SFX", "Russian(RU)"
    std::uint32_t id = 0;
    std::filesystem::path file;     // the .bnk where the report puts it
    std::filesystem::path package;  // no such file: the .pck that keeps the bank, if one does
    bool exists = false;            // `file` is there
};

struct IndexedEvent {
    std::uint32_t id = 0;
    std::string name;
    std::size_t bank = 0;  // index in EventIndex::banks()
};

// A bank kept in a package, to open after the package (Workspace::packed_bank_input).
struct PackedBankRef {
    std::filesystem::path package;
    std::uint32_t bank = 0;
};

class EventIndex {
public:
    // Every SoundbanksInfo under `folder` (.json, else .xml), then the
    // <bank>.json/.xml of the banks no SoundbanksInfo lists. A report that
    // can't be read is logged and skipped.
    static EventIndex build(const std::filesystem::path& folder, const wwiser::Logger& logger,
                            std::stop_token stop = {});

    const std::filesystem::path& folder() const noexcept { return folder_; }
    const std::vector<IndexedBank>& banks() const noexcept { return banks_; }
    const std::vector<IndexedEvent>& events() const noexcept { return events_; }
    std::size_t reports() const noexcept { return reports_; }

    // Indices of the events whose name has `text` in it (any case), or whose
    // id it is; at most `limit`, in the order of the banks. Without `absent`
    // only the events of banks that can be opened (a file or a package): a
    // game's report lists the banks of every language, the game folder may
    // have one.
    std::vector<std::size_t> find(std::string_view text, std::size_t limit, bool absent = false) const;
    // The bank is on disk or in a package.
    bool can_open(const IndexedBank& bank) const noexcept { return bank.exists || !bank.package.empty(); }

    // What to load for the banks of these events: the bank files below the
    // folder (with the folder as their base), the packages of the banks
    // without a file, and those banks. Banks with neither are left out.
    struct Opening {
        std::vector<InputFile> inputs;
        std::vector<PackedBankRef> packed;
        std::size_t missing = 0;  // banks with neither a file nor a package
    };
    Opening opening(std::span<const std::size_t> events) const;

private:
    std::filesystem::path folder_;
    std::vector<IndexedBank> banks_;
    std::vector<IndexedEvent> events_;
    std::vector<std::string> lower_names_;  // of events_, for find()
    std::size_t reports_ = 0;
};

// The inputs of the packed banks of `refs` whose package is open and not
// opened from that entry yet (Workspace::packed_bank_input).
std::vector<PackedBankInput> packed_inputs(const Workspace& workspace, std::span<const PackedBankRef> refs);

}  // namespace wq
