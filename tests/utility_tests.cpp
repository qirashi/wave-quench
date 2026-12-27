#include "core/event_reports.h"
#include "core/fnv_search.h"
#include "core/media_names.h"
#include "core/name_bases.h"
#include "core/version_compare.h"
#include "core/xorpad_apply.h"

#include <wwiser/fnv.h>
#include <wwiser/parser.h>
#include <wwiser/soundbanks_info.h>

#include "../external/wwiserlib/tests/bank_builder.h"
#include "../external/wwiserlib/tests/sample_banks.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <stop_token>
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

TEST_CASE("read_name_base parses @version and groups [States]/[Switches] preserving duplicates") {
    TempDir dir("wq_name_base_groups_test");

    // Valid @version 1, grouped states/switches, shared values across groups, self-named switch, [Ungrouped].
    const auto file = dir.path / "sample.wqn";
    write_text_file(file,
                    "@version 1\n"
                    "@name Sample\n"
                    "[States]\n"
                    "SG_Flag\n"
                    "  SG_Flag_off\n"
                    "  SG_Flag_on\n"
                    "[Switches]\n"
                    "SW_One\n"
                    "  Shared_Off\n"
                    "  Shared_On\n"
                    "SW_Two\n"
                    "  Shared_Off\n"
                    "  Shared_On\n"
                    "wpn_auto_duck_30ms\n"
                    "  wpn_auto_duck_30ms\n"
                    "  wpn_auto_duck_0ms\n"
                    "[Ungrouped]\n"
                    "# [Events]\n"
                    "Play_Sound\n"
                    "  Indented_Event\n"
                    "Orphan_State\n"
                    "  Indented_Orphan\n"
                    "01_fg\n"
                    "Master Audio Bus\n");
    const NameBase base = read_name_base(file);
    CHECK(base.version == 1);
    CHECK(base.rejected_lines.empty());
    CHECK(base.unknown_tag_lines.empty());
    CHECK(base.unknown_section_lines.empty());
    REQUIRE(base.state_groups.size() == 1);
    CHECK(base.state_groups[0].group == "SG_Flag");
    CHECK(base.state_groups[0].values == std::vector<std::string>{"SG_Flag_off", "SG_Flag_on"});
    REQUIRE(base.switch_groups.size() == 3);
    CHECK(base.switch_groups[0].group == "SW_One");
    CHECK(base.switch_groups[0].values == std::vector<std::string>{"Shared_Off", "Shared_On"});
    CHECK(base.switch_groups[1].group == "SW_Two");
    CHECK(base.switch_groups[1].values == std::vector<std::string>{"Shared_Off", "Shared_On"});
    CHECK(base.switch_groups[2].group == "wpn_auto_duck_30ms");
    CHECK(base.switch_groups[2].values == std::vector<std::string>{"wpn_auto_duck_30ms", "wpn_auto_duck_0ms"});
    // Global names list stays deduplicated.
    CHECK(std::ranges::count(base.names, "Shared_Off") == 1);
    CHECK(std::ranges::count(base.names, "wpn_auto_duck_30ms") == 1);
    CHECK(std::ranges::find(base.names, "01_fg") != base.names.end());
    CHECK(std::ranges::find(base.names, "Master Audio Bus") != base.names.end());

    // Unknown sections warn and are read as ungrouped without binding indented values.
    const auto unknown_sec = dir.path / "unknown_sec.wqn";
    write_text_file(unknown_sec,
                    "@version 1\n"
                    "[Events]\n"
                    "Play_A\n"
                    "  Play_Child\n"
                    "[Custom]\n"
                    "Bus Name\n");
    const NameBase unk = read_name_base(unknown_sec);
    CHECK(unk.unknown_section_lines == std::vector<std::size_t>{2, 5});
    CHECK(unk.rejected_lines.empty());
    CHECK(unk.state_groups.empty());
    CHECK(unk.switch_groups.empty());
    CHECK(unk.names == std::vector<std::string>{"Play_A", "Play_Child", "Bus Name"});

    // [States] and [Switches] require strict Wwise identifiers and a parent group for indented lines.
    const auto strict_file = dir.path / "strict.wqn";
    write_text_file(strict_file,
                    "@version 1\n"
                    "[States]\n"
                    "  Orphan_Before_Group\n"
                    "01_bad\n"
                    "Bad State\n"
                    "SG_Valid\n"
                    "  SG_Valid_on\n"
                    "[Switches]\n"
                    "  Orphan_Switch\n"
                    "SW-Invalid\n"
                    "SW_Valid\n"
                    "  SW_Valid_on\n");
    const NameBase strict = read_name_base(strict_file);
    CHECK(strict.unknown_section_lines.empty());
    CHECK(strict.rejected_lines == std::vector<std::size_t>{3, 4, 5, 9, 10});
    REQUIRE(strict.state_groups.size() == 1);
    CHECK(strict.state_groups[0].group == "SG_Valid");
    CHECK(strict.state_groups[0].values == std::vector<std::string>{"SG_Valid_on"});
    REQUIRE(strict.switch_groups.size() == 1);
    CHECK(strict.switch_groups[0].group == "SW_Valid");
    CHECK(strict.switch_groups[0].values == std::vector<std::string>{"SW_Valid_on"});
    CHECK(strict.names == std::vector<std::string>{"SG_Valid", "SG_Valid_on", "SW_Valid", "SW_Valid_on"});

    // Invalid and omitted @version.
    const auto no_ver = dir.path / "nover.wqn";
    write_text_file(no_ver, "Play_A\n");
    CHECK_FALSE(read_name_base(no_ver).version.has_value());

    const auto bad_ver = dir.path / "badver.wqn";
    write_text_file(bad_ver,
                    "@version 0\n"
                    "@version abc\n"
                    "@version:en 1\n"
                    "Play_A\n");
    const NameBase bad = read_name_base(bad_ver);
    CHECK_FALSE(bad.version.has_value());
    CHECK(bad.unknown_tag_lines.size() == 3);

    // Check the bundled v1 dictionaries and the v2 media database.
    const fs::path names_dir = WQ_NAMES_DIR;
    const auto bundled = find_name_bases(names_dir);
    REQUIRE(bundled.size() >= 7);
    for (const auto& path : bundled) {
        const NameBase b = read_name_base(path);
        INFO(path.string());
        CHECK(b.version == (b.media.empty() ? 1 : 2));
        CHECK(b.rejected_lines.empty());
        CHECK(b.unknown_tag_lines.empty());
        CHECK(b.unknown_section_lines.empty());
    }
    const NameBase sfx = read_name_base(names_dir / "wot_media_sfx.wqn");
    CHECK(sfx.names.empty());
    CHECK(sfx.media.size() == 23509);
    CHECK(sfx.media.at(59050794) == "dog_tags/hangar/dt_locked_reset_button_03.wav");
    CHECK_FALSE(sfx.media.contains(14890));  // localized voice
    const NameBase wot = read_name_base(names_dir / "wot_common.wqn");
    const auto find_group = [](const std::vector<SyncGroupEntry>& groups, std::string_view name)
        -> const SyncGroupEntry* {
        const auto it = std::ranges::find(groups, name, &SyncGroupEntry::group);
        return it == groups.end() ? nullptr : &*it;
    };
    const auto* mode_sel = find_group(wot.state_groups, "STATE_mode_selector");
    REQUIRE(mode_sel != nullptr);
    CHECK(mode_sel->values == std::vector<std::string>{"STATE_mode_selector_on", "STATE_mode_selector_off"});
    const auto* tasks = find_group(wot.state_groups, "STATE_hangar_place_tasks");
    REQUIRE(tasks != nullptr);
    CHECK(std::ranges::find(tasks->values, "STATE_hangar_place_tasks_daily") != tasks->values.end());
    CHECK(std::ranges::find(tasks->values, "STATE_hangar_place_tasks_battle_matters") != tasks->values.end());
    const auto* gear03 = find_group(wot.switch_groups, "SWITCH_int_trds_gear_03");
    REQUIRE(gear03 != nullptr);
    CHECK(gear03->values == std::vector<std::string>{"SWITCH_int_trds_gear_on", "SWITCH_int_trds_gear_off"});
    const auto* duck30 = find_group(wot.switch_groups, "wpn_auto_duck_30ms");
    REQUIRE(duck30 != nullptr);
    CHECK(duck30->values == std::vector<std::string>{"wpn_auto_duck_30ms", "wpn_auto_duck_0ms"});
    const auto* duck50 = find_group(wot.switch_groups, "wpn_auto_duck_50ms");
    REQUIRE(duck50 != nullptr);
    CHECK(duck50->values == std::vector<std::string>{"wpn_auto_duck_50ms", "wpn_auto_duck_0ms"});
}

TEST_CASE("read_name_base_header reads leading tags without parsing the body") {
    TempDir dir("wq_name_header");
    const auto file = dir.path / "custom_base.wqn";
    write_text_file(file,
                    "\xEF\xBB\xBF# comment\n\n@version 2\n@name Локализация\n@name:en Localization\n"
                    "@title Описание\n@title:en Description\n[Media]\n@name IgnoredAfterBody\n42 bad.wav\n");
    const NameBaseHeader header = read_name_base_header(file);
    CHECK(header.version == 2);
    CHECK(header.name.in("ru") == "Локализация");
    CHECK(header.name.in("en") == "Localization");
    CHECK(header.title.in("ru") == "Описание");
    CHECK(header.title.in("en") == "Description");

    const auto untagged = dir.path / "plain_list.wqn";
    write_text_file(untagged, "Play_A\n");
    const NameBaseHeader fallback = read_name_base_header(untagged);
    CHECK_FALSE(fallback.version.has_value());
    CHECK(fallback.name.in("en") == "plain_list");

    const NameBaseHeader sfx = read_name_base_header(fs::path(WQ_NAMES_DIR) / "wot_media_sfx.wqn");
    CHECK(sfx.version == 2);
    CHECK(sfx.name.in("en") == "World of Tanks");
    CHECK(sfx.title.in("en") == "Source WAV paths for SFX media");
}

TEST_CASE("read_name_base_text parses version tags and rejects HTML") {
    const NameBase v1 = read_name_base_text("@version 1\n@name Test\nPlay_A\n", "test.wqn");
    CHECK(v1.version == 1);
    CHECK(v1.names == std::vector<std::string>{"Play_A"});

    const NameBase future = read_name_base_text("@version 3\nPlay_Future\n", "future.wqn");
    REQUIRE(future.version.has_value());
    CHECK(*future.version > kSupportedNameBaseVersion);

    const NameBase html = read_name_base_text("<!doctype html><html><body>Error</body></html>\n", "error.wqn");
    CHECK(html.names.empty());
}

TEST_CASE("v2 media IDs are independent of hashes and reject unsafe paths") {
    const auto base = read_name_base_text(
        "@version 2\nPlay_Test\n[Media]\n42 dir\\Test file.WAV\n"
        "42 dir/Test file.WAV\n42 other.wav\n0 bad.wav\n-1 bad.wav\n1 ../bad.wav\n"
        "2 C:\\bad.wav\n3 /bad.wav\n4 bad.wem\n[Ungrouped]\nPlay_Another\n");
    CHECK(base.size() == 3);
    CHECK(base.media.at(42) == "dir/Test file.WAV");
    CHECK(base.rejected_lines == std::vector<std::size_t>{6, 7, 8, 9, 10, 11, 12});
    CHECK(count_found(base, {42}, {}) == 0);
    CHECK(count_found(base, {wwiser::fnv::hash("Play_Test")}, {42}) == 2);
    wwiser::Names names;
    names.add(42, "ExistingObject");
    CHECK(add_name_base(names, base) == 3);
    CHECK(names.row(42)->guidname == "ExistingObject");
    CHECK(source_file_name(&names, 42) == "Test file");
    CHECK(add_name_base(names, read_name_base_text("@version 2\n[Media]\n42 other.wav")) == 0);
    CHECK(source_file_name(&names, 42) == "Test file");
    // Media-only entries must not create NameRow entries that block hash lookups.
    wwiser::Names media_only;
    CHECK(add_name_base(media_only, read_name_base_text("@version 2\n[Media]\n777 dir/only_media.wav")) == 1);
    CHECK_FALSE(media_only.row(777));
    CHECK(source_file_name(&media_only, 777) == "only_media");
}

TEST_CASE("a WAV mapping and a hashed name sharing an ID work in either order") {
    const auto id = wwiser::fnv::hash("Play_Test");
    const auto events = read_name_base_text("Play_Test\n");
    const auto media = read_name_base_text("@version 2\n[Media]\n" + std::to_string(id) + " folder/file.wav");
    for (const bool media_first : {true, false}) {
        wwiser::Names names;
        CHECK(add_name_base(names, media_first ? media : events) == 1);
        CHECK(add_name_base(names, media_first ? events : media) == 1);
        CHECK(add_name_base(names, events) == 0);
        CHECK(add_name_base(names, media) == 0);
        REQUIRE(names.row(id));
        CHECK(names.row(id)->hashname == "Play_Test");
        CHECK_FALSE(names.row(id)->guidname.has_value());
        CHECK(source_file_name(&names, id) == "file");
    }
}

TEST_CASE("report WAV conflicts are not overridden by media bases or guidname fallback") {
    TempDir dir("wq_media_conflict");
    const auto report = dir.path / "SoundbanksInfo.json";
    write_text_file(report, R"({"Files":[
        {"Id":88,"ShortName":"first.wav","Language":"SFX"},
        {"Id":88,"ShortName":"second.wav","Language":"SFX"}
    ]})");
    wwiser::Names names;
    REQUIRE(names.load_soundbanks_json(report));
    CHECK(raw_media_source_wav(&names, 88, "SFX").empty());
    CHECK(add_name_base(names, read_name_base_text("@version 2\n[Media]\n88 fallback.wav")) == 0);
    CHECK(raw_media_source_wav(&names, 88, "SFX").empty());
    CHECK(source_file_name(&names, 88, "SFX").empty());
}

TEST_CASE("media import merges reports, tracks conflicts, and handles edge cases") {
    TempDir dir("wq_media_base");
    const auto output = dir.path / "result.wqn";
    const std::array reports{dir.path / "one.xml", dir.path / "two.json"};
    write_text_file(
        reports[0],
        R"(<Media><File OtherId="Id='67'" Note="a > b" Id = "42"><ShortName>A &amp; &#38; &#x26; B.wav</ShortName></File><File Id="43"><ShortName><![CDATA[cd/raw & file.wav]]></ShortName></File><File Id="55"><ShortName>first.wav</ShortName></File></Media>)");
    write_text_file(
        reports[1],
        R"({"Media":[{"Id":11,"Name":"ignored.wav"},{"Id":55,"ShortName":"second.wav"},{"Id":"66","ShortName":"folder\\test \u0436.wav"}]})");
    const auto result = import_media_base(reports, output);
    CHECK(result.written == 3);
    CHECK(result.skipped_conflicts == 1);
    const auto base = read_name_base(output);
    CHECK(base.version == 2);
    CHECK(base.media.at(42) == "A & & & B.wav");
    CHECK(base.media.at(43) == "cd/raw & file.wav");
    CHECK(base.media.at(66) == "folder/test \xD0\xB6.wav");
    CHECK_FALSE(base.media.contains(55));
    CHECK_THROWS(import_media_base(reports, output));

    const auto bad_json = dir.path / "bad.json";
    const auto bad_out = dir.path / "bad.wqn";
    write_text_file(bad_json, R"({"Media":[{"Id":10,"ShortName":"ok.wav"})");
    CHECK_THROWS(import_media_base(std::span(&bad_json, 1), bad_out));
    CHECK_FALSE(fs::exists(bad_out));
}

TEST_CASE("validate_xorpad checks length, zero prefix, and version mask") {
    CHECK(validate_xorpad({}) == XorpadKeyError::Empty);
    const std::vector<std::uint8_t> short_key(11, 0);
    CHECK(validate_xorpad(short_key) == XorpadKeyError::TooShort);

    std::vector<std::uint8_t> bad_prefix(24, 0);
    bad_prefix[3] = 1;
    bad_prefix[8] = 0x97;
    bad_prefix[10] = 0xF5;
    CHECK(validate_xorpad(bad_prefix) == XorpadKeyError::NonZeroPrefix);

    const std::vector<std::uint8_t> zero_mask(24, 0);
    CHECK(validate_xorpad(zero_mask) == XorpadKeyError::ZeroVersionMask);

    // Real WoT 24-byte key layout: 8 zero bytes + 4 x u32 masks.
    const std::vector<std::uint8_t> valid_key{
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x97, 0xB2, 0xF5, 0xD2, 0x7E, 0xA8, 0x7D, 0xC5,
        0x03, 0x05, 0x0C, 0xD1, 0xD4, 0x03, 0x04, 0x6B,
    };
    CHECK(validate_xorpad(valid_key) == XorpadKeyError::None);
}

TEST_CASE("apply_xorpad encrypts, decrypts, skips idempotently, rejects bad files, and handles backups") {
    TempDir dir("wq_xorpad_apply_test");
    const std::vector<std::uint8_t> key{
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x97, 0xB2, 0xF5, 0xD2, 0x7E, 0xA8, 0x7D, 0xC5,
        0x03, 0x05, 0x0C, 0xD1, 0xD4, 0x03, 0x04, 0x6B,
    };
    const std::vector<std::uint8_t> other_key{
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xAC, 0xBC, 0x11, 0x92, 0x38, 0x70, 0x10, 0xA3,
        0x98, 0x62, 0xCF, 0xC9, 0x99, 0x47, 0xE0, 0x09,
    };

    const std::vector<std::uint8_t> wem{'R', 'I', 'F', 'F', 1, 2, 3, 4};
    const auto original = simple_event_bank(12345, 1001, 2002, 3003, 5005, wem);
    const auto bank_path = dir.path / "test.bnk";
    write_bytes_file(bank_path, original);

    const auto read_file = [](const fs::path& file) {
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        REQUIRE(in.good());
        std::vector<std::uint8_t> data(static_cast<std::size_t>(in.tellg()));
        in.seekg(0);
        in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        return data;
    };

    // Encrypt in-place with backup.
    auto jobs = plan_xorpad_files(std::array{bank_path});
    REQUIRE(jobs.size() == 1);
    const auto enc_report = apply_xorpad(jobs, key, {XorpadAction::Encrypt, true});
    CHECK(enc_report.processed == 1);
    CHECK(enc_report.skipped == 0);
    CHECK(enc_report.failures.empty());
    CHECK_FALSE(enc_report.cancelled);

    const auto encrypted = read_file(bank_path);
    CHECK(encrypted != original);
    CHECK(read_file(fs::path(bank_path).concat(".bak")) == original);

    // Without key, wwiser refuses the encrypted bank; with key it parses cleanly.
    CHECK_THROWS(wwiser::parse_bank_file(bank_path, wwiser::ParseOptions{.search_xorpad = false}));
    const auto parsed = wwiser::parse_bank_file(bank_path, wwiser::ParseOptions{.xorpad = key, .search_xorpad = false});
    REQUIRE(parsed != nullptr);
    CHECK(parsed->error_count() == 0);
    CHECK(parsed->id() == 12345);

    // Re-encrypting is idempotent (skipped) and does not overwrite .bak.
    const auto enc_again = apply_xorpad(jobs, key, {XorpadAction::Encrypt, true});
    CHECK(enc_again.processed == 0);
    CHECK(enc_again.skipped == 1);
    CHECK(enc_again.failures.empty());
    CHECK(read_file(fs::path(bank_path).concat(".bak")) == original);

    // Wrong key fails without altering the file.
    const auto wrong_key_report = apply_xorpad(jobs, other_key, {XorpadAction::Decrypt, false});
    CHECK(wrong_key_report.processed == 0);
    CHECK(wrong_key_report.skipped == 0);
    REQUIRE(wrong_key_report.failures.size() == 1);
    CHECK(wrong_key_report.failures.front().failure == XorpadFailureKind::DifferentKey);
    CHECK(read_file(bank_path) == encrypted);

    // Decrypt restores original bytes identically.
    const auto dec_report = apply_xorpad(jobs, key, {XorpadAction::Decrypt, false});
    CHECK(dec_report.processed == 1);
    CHECK(dec_report.skipped == 0);
    CHECK(dec_report.failures.empty());
    CHECK(read_file(bank_path) == original);

    // Re-decrypting plain bank skips.
    const auto dec_again = apply_xorpad(jobs, key, {XorpadAction::Decrypt, false});
    CHECK(dec_again.processed == 0);
    CHECK(dec_again.skipped == 1);
    CHECK(dec_again.failures.empty());

    // Non-bank and too-short files fail without modification.
    const auto bad_bank = dir.path / "not_a_bank.bnk";
    const std::vector<std::uint8_t> not_bank{'N', 'O', 'P', 'E', 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    write_bytes_file(bad_bank, not_bank);
    const auto tiny_bank = dir.path / "tiny.bnk";
    const std::vector<std::uint8_t> tiny{'B', 'K', 'H', 'D', 1, 2};
    write_bytes_file(tiny_bank, tiny);
    const auto bad_report = apply_xorpad(plan_xorpad_files(std::array{bad_bank, tiny_bank}), key,
                                         {XorpadAction::Encrypt, false});
    REQUIRE(bad_report.failures.size() == 2);
    CHECK(bad_report.failures[0].failure == XorpadFailureKind::NotABank);
    CHECK(bad_report.failures[1].failure == XorpadFailureKind::TooShort);
    CHECK(read_file(bad_bank) == not_bank);
    CHECK(read_file(tiny_bank) == tiny);

    // Invalid key throws.
    CHECK_THROWS_AS(apply_xorpad(jobs, {}, {XorpadAction::Encrypt, false}), std::invalid_argument);

    // Pre-cancelled stop token stops immediately.
    std::stop_source stop;
    stop.request_stop();
    const auto cancelled = apply_xorpad(jobs, key, {XorpadAction::Encrypt, false}, {}, stop.get_token());
    CHECK(cancelled.cancelled);
    CHECK(cancelled.processed == 0);
}

TEST_CASE("plan_xorpad_folder and plan_xorpad_files handle structure, collisions, and big-endian banks") {
    TempDir dir("wq_xorpad_plan_test");
    const auto in_dir = dir.path / "in";
    const auto out_dir = dir.path / "out";
    const std::vector<std::uint8_t> wem{'R', 'I', 'F', 'F', 1, 2, 3, 4};
    const auto bank = simple_event_bank(1, 1001, 2002, 3003, 5005, wem);

    const auto root_bnk = in_dir / "main.bnk";
    const auto ru_bnk = in_dir / "ru" / "voiceover.bnk";
    const auto en_bnk = in_dir / "en" / "voiceover.bnk";
    write_bytes_file(root_bnk, bank);
    write_bytes_file(ru_bnk, bank);
    write_bytes_file(en_bnk, bank);

    const auto flat_jobs = plan_xorpad_folder(in_dir, false, out_dir);
    REQUIRE(flat_jobs.size() == 1);
    CHECK(flat_jobs.front().destination == out_dir / "main.bnk");

    const auto rec_jobs = plan_xorpad_folder(in_dir, true, out_dir);
    REQUIRE(rec_jobs.size() == 3);
    const std::vector<std::uint8_t> key{
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x97, 0xB2, 0xF5, 0xD2, 0x7E, 0xA8, 0x7D, 0xC5,
        0x03, 0x05, 0x0C, 0xD1, 0xD4, 0x03, 0x04, 0x6B,
    };
    const auto report = apply_xorpad(rec_jobs, key, {XorpadAction::Encrypt, false});
    CHECK(report.processed == 3);
    CHECK(report.failures.empty());
    CHECK(fs::exists(out_dir / "main.bnk"));
    CHECK(fs::exists(out_dir / "ru" / "voiceover.bnk"));
    CHECK(fs::exists(out_dir / "en" / "voiceover.bnk"));

    // Colliding filenames preserve relative paths under their common parent.
    const auto collided = plan_xorpad_files(std::array{ru_bnk, en_bnk}, dir.path / "collided");
    REQUIRE(collided.size() == 2);
    CHECK(collided[0].destination == dir.path / "collided" / "ru" / "voiceover.bnk");
    CHECK(collided[1].destination == dir.path / "collided" / "en" / "voiceover.bnk");

    // Big-endian BKHD round-trip.
    const std::vector<std::uint8_t> be_bank{
        'B', 'K', 'H', 'D',
        0x00, 0x00, 0x00, 0x14,  // size = 20 (big-endian)
        0x00, 0x00, 0x00, 0x87,  // version = 135 (big-endian)
        0x00, 0x00, 0x30, 0x39,  // bank id
        0x00, 0x00, 0x00, 0x00,  // language id
        0x00, 0x00, 0x00, 0x10,  // flags
        0x00, 0x00, 0x00, 0x00,  // project id
    };
    const std::vector<std::uint8_t> be_key{
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0xD2, 0xF5, 0xB2, 0x97, 0xC5, 0x7D, 0xA8, 0x7E,
        0xD1, 0x0C, 0x05, 0x03, 0x6B, 0x04, 0x03, 0xD4,
    };
    const auto be_path = dir.path / "be.bnk";
    write_bytes_file(be_path, be_bank);
    const auto be_jobs = plan_xorpad_files(std::array{be_path});
    CHECK(apply_xorpad(be_jobs, be_key, {XorpadAction::Encrypt, false}).processed == 1);
    CHECK(apply_xorpad(be_jobs, be_key, {XorpadAction::Decrypt, false}).processed == 1);
    std::ifstream in(be_path, std::ios::binary | std::ios::ate);
    std::vector<std::uint8_t> be_after(static_cast<std::size_t>(in.tellg()));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(be_after.data()), static_cast<std::streamsize>(be_after.size()));
    CHECK(be_after == be_bank);
}

TEST_CASE("plan_xorpad_inputs handles single folder, loose files, and mixed inputs") {
    TempDir dir("wq_xorpad_inputs_test");
    const auto dir_a = dir.path / "dir_a";
    const auto dir_b = dir.path / "dir_b";
    const auto loose = dir.path / "loose.bnk";
    const auto out_dir = dir.path / "out";
    const std::vector<std::uint8_t> wem{'R', 'I', 'F', 'F', 1, 2, 3, 4};
    const auto bank = simple_event_bank(1, 1001, 2002, 3003, 5005, wem);

    write_bytes_file(dir_a / "a.bnk", bank);
    write_bytes_file(dir_a / "sub" / "a_sub.bnk", bank);
    write_bytes_file(dir_b / "b.bnk", bank);
    write_bytes_file(loose, bank);

    // Single folder delegates to plan_xorpad_folder.
    const auto single_dir = plan_xorpad_inputs(std::array{dir_a}, false, out_dir);
    REQUIRE(single_dir.size() == 1);
    CHECK(single_dir.front().destination == out_dir / "a.bnk");

    // Loose files delegate to plan_xorpad_files.
    const auto loose_only = plan_xorpad_inputs(std::array{loose, dir_b / "b.bnk"}, true, out_dir);
    REQUIRE(loose_only.size() == 2);
    CHECK(loose_only[0].destination == out_dir / "loose.bnk");
    CHECK(loose_only[1].destination == out_dir / "b.bnk");

    // Mixed inputs: each folder gets its own leaf directory under output; duplicates dropped.
    const auto mixed_out = plan_xorpad_inputs(std::array{dir_a, dir_b, loose, dir_b / "b.bnk"}, true, out_dir);
    REQUIRE(mixed_out.size() == 4);
    CHECK(mixed_out[0].destination == out_dir / "dir_a" / "a.bnk");
    CHECK(mixed_out[1].destination == out_dir / "dir_a" / "sub" / "a_sub.bnk");
    CHECK(mixed_out[2].destination == out_dir / "dir_b" / "b.bnk");
    CHECK(mixed_out[3].destination == out_dir / "loose.bnk");

    // Mixed inputs in-place keep destination == source.
    const auto mixed_inplace = plan_xorpad_inputs(std::array{dir_a, loose}, true);
    REQUIRE(mixed_inplace.size() == 3);
    for (const auto& job : mixed_inplace) {
        CHECK(job.source == job.destination);
    }
}
