#include "core/event_reports.h"
#include "core/fnv_search.h"
#include "core/version_compare.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>
#include <wwiser/soundbanks_info.h>

#include "../external/wwiserlib/tests/bank_builder.h"
#include "../external/wwiserlib/tests/sample_banks.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace wq;
namespace fs = std::filesystem;

struct TempDir {
    fs::path path;
    explicit TempDir(const char* prefix) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / (std::string(prefix) + "-" + std::to_string(stamp));
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

void write_bytes_file(const fs::path& file, const std::vector<std::uint8_t>& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(out.good());
}

void write_text_file(const fs::path& file, std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    REQUIRE(out.good());
}

std::vector<std::uint8_t> simple_event_bank(std::uint32_t bank_id, std::uint32_t event_id, std::uint32_t action_id,
                                            std::uint32_t sound_id, std::uint32_t media_id,
                                            const std::vector<std::uint8_t>& wem) {
    BankBuilder hirc;
    hirc.u32(3);
    BankBuilder ev;
    ev.u32(event_id).u8(1).u32(action_id);
    hirc.u8(0x04).u32(static_cast<std::uint32_t>(ev.data().size()));
    for (const auto b : ev.data()) hirc.u8(b);

    BankBuilder act;
    act.u32(action_id).u16(0x0403).u32(sound_id).u8(0).u8(0).u8(0).u8(4).u32(1);
    hirc.u8(0x03).u32(static_cast<std::uint32_t>(act.data().size()));
    for (const auto b : act.data()) hirc.u8(b);

    BankBuilder snd;
    snd.u32(sound_id).u32(0x00040001).u8(0).u32(media_id).u32(static_cast<std::uint32_t>(wem.size())).u8(0);
    snd.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
    snd.u8(0).u8(0).u8(0).u8(0).u32(0).u8(0).u8(0).u16(0).u8(0).u8(0).u8(0).u8(0).u16(0);
    hirc.u8(0x02).u32(static_cast<std::uint32_t>(snd.data().size()));
    for (const auto b : snd.data()) hirc.u8(b);

    BankBuilder didx;
    didx.u32(media_id).u32(0).u32(static_cast<std::uint32_t>(wem.size()));
    BankBuilder data_chunk;
    for (const auto b : wem) data_chunk.u8(b);

    BankBuilder bkhd;
    bkhd.u32(135).u32(bank_id).u32(0).u32(0).u32(0);
    BankBuilder bank;
    bank.chunk("BKHD", bkhd).chunk("DIDX", didx).chunk("DATA", data_chunk).chunk("HIRC", hirc);
    return bank.data();
}

}  // namespace

TEST_CASE("recover_fnv finds exact matches, normalizes alphabet, filters heuristic, and handles errors") {
    FnvSearch job;
    CHECK_THROWS_AS(recover_fnv(job, "", "", "", 1, 2, true, 0, {}), std::invalid_argument);
    CHECK_THROWS_AS(recover_fnv(job, "", "", "abc", -1, 2, true, 0, {}), std::invalid_argument);
    CHECK_THROWS_AS(recover_fnv(job, "", "", "abc", 1, 13, true, 0, {}), std::invalid_argument);
    CHECK_THROWS_AS(recover_fnv(job, "", "", "abc", 3, 2, true, 0, {}), std::invalid_argument);

    // Exact match with prefix/suffix and uppercase+duplicate alphabet normalization.
    std::vector<std::string> hits;
    const auto target = wwiser::fnv::hash("play_hit_01");
    recover_fnv(job, "play_", "_01", "HHIIT", 3, 3, true, target, [&](const std::string& name) {
        hits.push_back(name);
    });
    REQUIRE(hits.size() == 1);
    CHECK(hits.front() == "play_hit_01");
    CHECK(job.checked.load() > 0);

    // length == 0 matches prefix+suffix directly.
    hits.clear();
    FnvSearch zero_job;
    recover_fnv(zero_job, "play_", "fx", "abc", 0, 0, false, wwiser::fnv::hash("play_fx"),
                [&](const std::string& name) { hits.push_back(name); });
    CHECK(hits == std::vector<std::string>{"play_fx"});

    // Heuristic filters unusual names ("1a__"); disabling heuristic finds them.
    const auto weird = wwiser::fnv::hash("1a__");
    hits.clear();
    FnvSearch h_on;
    recover_fnv(h_on, "1", "_", "a_", 2, 2, true, weird, [&](const std::string& name) { hits.push_back(name); });
    CHECK(hits.empty());
    FnvSearch h_off;
    recover_fnv(h_off, "1", "_", "a_", 2, 2, false, weird, [&](const std::string& name) { hits.push_back(name); });
    CHECK(std::ranges::find(hits, "1a__") != hits.end());

    // Pre-stopped job produces no matches.
    hits.clear();
    FnvSearch stopped;
    stopped.stop = true;
    recover_fnv(stopped, "play_", "_01", "hit", 3, 3, true, target,
                [&](const std::string& name) { hits.push_back(name); });
    CHECK(hits.empty());
}

TEST_CASE("compare_versions detects changes, moves, indirect event impacts, field diffs, and media") {
    TempDir dir("wq_version_compare_test");
    const auto old_dir = dir.path / "old";
    const auto new_dir = dir.path / "new";

    const std::vector<std::uint8_t> wem_a{'R', 'I', 'F', 'F', 1, 2, 3, 4};
    const std::vector<std::uint8_t> wem_b{'R', 'I', 'F', 'F', 5, 6, 7, 8};

    // Bank with event 1001 -> action 2002 -> sound 3003 -> media 5005.
    // Sound media changes in new version => event 1001 is indirectly Modified.
    write_bytes_file(old_dir / "main.bnk", simple_event_bank(1, 1001, 2002, 3003, 5005, wem_a));
    write_bytes_file(new_dir / "main.bnk", simple_event_bank(2, 1001, 2002, 3003, 5005, wem_b));
    // Added loose WEM (uppercase extension tests case-insensitive comparison_media).
    write_bytes_file(new_dir / "7777.WEM", wem_b);
    // Removed loose WEM.
    write_bytes_file(old_dir / "6666.wem", wem_a);

    // Moved object: sound 9001 moves from bank_a.bnk to bank_b.bnk.
    write_bytes_file(old_dir / "bank_a.bnk", simple_event_bank(2, 1101, 2101, 9001, 5101, wem_a));
    write_bytes_file(new_dir / "bank_b.bnk", simple_event_bank(2, 1101, 2101, 9001, 5101, wem_a));

    CompareProgress progress;
    const auto result = compare_versions(old_dir, new_dir, progress);
    CHECK(progress.done == progress.total);

    const auto find_change = [&](CompareKind kind, std::string_view id, CompareChange ch) -> const VersionChange* {
        for (const auto& row : result.changes) {
            if (row.kind == kind && row.id == id && row.change == ch) return &row;
        }
        return nullptr;
    };

    const auto* indirect_ev = find_change(CompareKind::Event, "1001", CompareChange::Modified);
    REQUIRE(indirect_ev != nullptr);
    CHECK(indirect_ev->indirect);

    CHECK(find_change(CompareKind::Media, "7777", CompareChange::Added) != nullptr);
    CHECK(find_change(CompareKind::Media, "6666", CompareChange::Removed) != nullptr);

    const auto* added_moved = find_change(CompareKind::Object, "9001", CompareChange::Added);
    REQUIRE(added_moved != nullptr);
    CHECK(added_moved->moved_from == "bank_a.bnk");
    CHECK(added_moved->moved_to == "bank_b.bnk");

    // comparison_media reads uppercase .WEM and embedded bank media.
    const auto* added_wem = find_change(CompareKind::Media, "7777", CompareChange::Added);
    REQUIRE(added_wem != nullptr);
    CHECK(comparison_media(new_dir, *added_wem) == wem_b);

    const auto* mod_media = find_change(CompareKind::Media, "5005", CompareChange::Modified);
    REQUIRE(mod_media != nullptr);
    CHECK(comparison_media(old_dir, *mod_media) == wem_a);
    CHECK(comparison_media(new_dir, *mod_media) == wem_b);

    // compare_fields diffs recursively on bank level (dwSoundBankID changed 1 -> 2).
    const auto* main_bank = find_change(CompareKind::Bank, "", CompareChange::Modified);
    REQUIRE(main_bank != nullptr);
    const auto fields = compare_fields(old_dir, new_dir, *main_bank);
    CHECK(std::ranges::any_of(fields, [](const CompareField& f) { return f.change == CompareChange::Modified; }));
}

TEST_CASE("EventReports and report_duration_differs handle JSON reports and edge cases") {
    using wwiser::InfoDuration;
    using wwiser::InfoDurationType;
    CHECK(report_duration_differs({InfoDurationType::Infinite}, 1.0, false));
    CHECK_FALSE(report_duration_differs({InfoDurationType::Infinite}, 1.0, true));
    CHECK(report_duration_differs({InfoDurationType::OneShot, 1.0, 2.0}, 1.5, true));
    CHECK_FALSE(report_duration_differs({InfoDurationType::OneShot, 1.0, 2.0}, 1.5, false));
    CHECK_FALSE(report_duration_differs({InfoDurationType::OneShot, 1.0, 2.0}, 2.03, false));  // within 50ms tolerance
    CHECK(report_duration_differs({InfoDurationType::OneShot, 1.0, 2.0}, 2.2, false));
    CHECK(report_duration_differs({InfoDurationType::OneShot, 1.0, 2.0}, 0.8, false));
    CHECK_FALSE(report_duration_differs({InfoDurationType::OneShot, 1.0, 2.0}, 0.0, false));
    CHECK_FALSE(report_duration_differs({InfoDurationType::OneShot, 1.0, 2.0},
                                        std::numeric_limits<double>::quiet_NaN(), false));
    CHECK_FALSE(report_duration_differs({InfoDurationType::OneShot, 3.0, 1.0}, 2.0, false));  // inverted range

    wwiser::InfoSwitchNode child_a;
    child_a.guid = "{A}";
    child_a.value = wwiser::InfoGroupValue{0, "Wood", 0, "Material", false};
    child_a.media = {10, 20};
    wwiser::InfoSwitchNode child_b;
    child_b.guid = "{B}";
    child_b.media = {20, 30};
    wwiser::InfoSwitchNode root_node;
    root_node.guid = "{ROOT}";
    root_node.children = {child_a, child_b};
    CHECK(switch_node_label(child_a) == "Material: Wood");
    CHECK(switch_node_label(child_b) == "{B}");
    CHECK(switch_node_media(root_node) == std::vector<std::uint32_t>{10, 20, 30});

    TempDir dir("wq_event_reports_test");
    const auto report_path = dir.path / "SoundbanksInfo.json";
    constexpr std::string_view json = R"({
      "SoundBanksInfo": {
        "SoundBanks": [{
          "Id": "1",
          "ShortName": "Test",
          "Path": "Test.bnk",
          "IncludedEvents": [{
            "Id": "1001",
            "Name": "TestEvent",
            "DurationType": "OneShot",
            "DurationMin": "1.0",
            "DurationMax": "2.5"
          }]
        }]
      }
    })";
    write_text_file(report_path, json);
    const auto bank_bytes = simple_event_bank(1, 1001, 2002, 3003, 5005, {1, 2, 3, 4});
    const auto bank_path = dir.path / "Test.bnk";
    write_bytes_file(bank_path, bank_bytes);
    const auto bank = wwiser::parse_bank_file(bank_path);
    const wwiser::Root* banks[] = {bank.get()};

    // add() reads report from disk.
    EventReports reports_add;
    reports_add.add(banks, {});
    const auto dur = reports_add.duration(1001);
    REQUIRE(dur.has_value());
    CHECK(dur->type == InfoDurationType::OneShot);
    CHECK(dur->min == 1.0);
    CHECK(dur->max == 2.5);

    // expect() / take() / add_expected() reads report from supplied text without re-reading disk.
    EventReports reports_step;
    reports_step.expect(banks);
    reports_step.take(report_path, json);
    reports_step.add_expected({});
    REQUIRE(reports_step.duration(1001).has_value());
    CHECK(reports_step.duration(1001)->max == 2.5);
}
