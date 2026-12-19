#include "core/event_pick.h"
#include "core/music.h"
#include "core/rtpc.h"
#include "core/workspace.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include "../external/wwiserlib/tests/bank_builder.h"
#include "../external/wwiserlib/tests/sample_banks.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace {

using namespace wq;
using Catch::Approx;

constexpr std::uint32_t kSound = 4004;
constexpr std::uint32_t kParameter = 7007;

struct Action {
    std::uint16_t type = 0;
    std::int32_t delay = 0;  // ms
    std::int32_t random_min = 0;
    std::int32_t random_max = 0;
    float seek_ms = 0;
    bool snap = false;
};

void object(BankBuilder& hirc, std::uint8_t type, const BankBuilder& data) {
    hirc.u8(type).u32(static_cast<std::uint32_t>(data.data().size()));
    for (const std::uint8_t byte : data.data()) {
        hirc.u8(byte);
    }
}

void add_sound(BankBuilder& hirc, bool rtpc, bool states) {
    BankBuilder data;
    data.u32(kSound).u32(0x00040001).u8(0).u32(5004).u32(4).u8(0);
    data.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
    data.u8(0).u8(0);                     // empty property bundles
    data.u8(0);                           // positioning
    data.u8(0).u32(0);                    // auxiliary sends
    data.u8(0).u8(0).u16(0).u8(0).u8(0);  // advanced settings
    if (states) {
        // State group 6006, state 2 changes Volume through CAkState 8102.
        data.u8(1).u8(0).u8(2).u8(0);  // one state property: Volume, additive, not dB-scaled
        data.u8(1).u32(6006).u8(0).u8(1).u32(2).u32(8102);
    } else {
        data.u8(0).u8(0);  // empty StateChunk
    }
    if (rtpc) {
        // A v135 Volume RTPC: parameter 0 maps to 0 dB, parameter 1 to -12 dB.
        data.u16(1).u32(kParameter).u8(0).u8(2).u8(0).u32(9009).u8(0).u16(2);
        data.u32(std::bit_cast<std::uint32_t>(0.f)).u32(std::bit_cast<std::uint32_t>(0.f)).u32(4);
        data.u32(std::bit_cast<std::uint32_t>(1.f)).u32(std::bit_cast<std::uint32_t>(-12.f)).u32(4);
    } else {
        data.u16(0);
    }
    object(hirc, 0x02, data);
}

void add_state(BankBuilder& hirc) {
    BankBuilder data;
    data.u32(8102).u16(1).u16(0).u32(std::bit_cast<std::uint32_t>(-9.f));
    object(hirc, 0x01, data);
}

void add_action(BankBuilder& hirc, std::uint32_t id, const Action& action) {
    BankBuilder data;
    const auto kind = action.type & 0xFF00;
    data.u32(id).u16(action.type).u32(kind == 0x1300 ? kParameter : kSound).u8(0);
    const bool delay = action.delay != 0;
    const bool random = action.random_min != 0 || action.random_max != 0;
    data.u8(delay ? 1 : 0);
    if (delay) {
        data.u8(0x0F).u32(static_cast<std::uint32_t>(action.delay));
    }
    data.u8(random ? 1 : 0);
    if (random) {
        data.u8(0x0F)
            .u32(static_cast<std::uint32_t>(action.random_min))
            .u32(static_cast<std::uint32_t>(action.random_max));
    }
    if (kind == 0x0400) {
        data.u8(4).u32(1);  // Fade curve, bank ID
    } else if (kind == 0x1200) {
        data.u32(6006).u32(2);  // State group, state
    } else if (kind == 0x1E00) {
        data.u8(0).u32(std::bit_cast<std::uint32_t>(action.seek_ms)).u32(0).u32(0);
        data.u8(action.snap ? 1 : 0).u8(0);
    } else if (kind == 0x1300) {
        data.u8(4).u8(0).u8(1);  // Fade curve, bypass transition, absolute value
        data.u32(std::bit_cast<std::uint32_t>(1.f)).u32(0).u32(0).u8(0);
    } else {
        data.u8(4).u8(0).u8(0);  // Active fade curve, action bits, no exceptions
    }
    object(hirc, 0x03, data);
}

std::unique_ptr<wwiser::Root> bank_with(std::initializer_list<Action> actions, bool rtpc = false, bool states = false) {
    BankBuilder hirc;
    hirc.u32(static_cast<std::uint32_t>(actions.size() + 2 + (states ? 1 : 0)));
    BankBuilder event;
    event.u32(1001).u8(static_cast<std::uint8_t>(actions.size()));
    for (std::size_t i = 0; i < actions.size(); ++i) {
        event.u32(static_cast<std::uint32_t>(2002 + i));
    }
    object(hirc, 0x04, event);
    std::uint32_t id = 2002;
    for (const Action& action : actions) {
        add_action(hirc, id++, action);
    }
    add_sound(hirc, rtpc, states);
    if (states) {
        add_state(hirc);
    }
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("HIRC", hirc);
    return wwiser::parse_bank(bank.data(), "actions.bnk");
}

std::unique_ptr<wwiser::Root> legacy_stop_bank(std::uint32_t stop_type, std::optional<std::uint32_t> exception) {
    BankBuilder hirc;
    hirc.u32(4);
    BankBuilder event;
    event.u32(1001).u32(2).u32(2002).u32(2003);
    object(hirc, 0x04, event);

    BankBuilder play;
    play.u32(2002).u32(0x4011).u32(kSound).zeros(12).u32(37);
    play.zeros(12).u8(4).zeros(16).u32(0).u32(1);
    object(hirc, 0x03, play);

    BankBuilder stop;
    stop.u32(2003).u32(stop_type).u32(0).u32(400).zeros(8).u32(exception ? 37 : 33);
    stop.zeros(12).u8(4).zeros(16).u32(exception ? 1 : 0);
    if (exception) {
        stop.u32(*exception);
    }
    object(hirc, 0x03, stop);

    BankBuilder sound;
    sound.u32(kSound).u32(0x00010001).u32(1).u32(5005).u32(5005).u8(2);
    sound.zeros(14 + 48 + 10);                 // node flags, ranged properties, positioning and advanced settings
    sound.u32(0).u16(0).u16(1).u16(0).u16(0);  // states, RTPCs and loop
    object(hirc, 0x02, sound);

    BankBuilder header;
    header.u32(56).u32(1).u32(0).u32(0);
    BankBuilder bank;
    bank.chunk("BKHD", header).chunk("HIRC", hirc);
    return wwiser::parse_bank(bank.data(), "legacy-stop.bnk");
}

Pick pick(const wwiser::Root& bank, std::vector<double> markers = {}, std::uint32_t seed = 42) {
    const wwiser::Root* banks[] = {&bank};
    const wwiser::Hierarchy hierarchy(banks);
    const wwiser::Object* event = hierarchy.object(1001);
    REQUIRE(event);
    PickMemory memory;
    memory.random.seed(seed);
    return pick_sound(
        hierarchy, *event, {},
        [markers](std::int64_t) -> std::optional<MediaTime> { return MediaTime{1.0, std::nullopt, markers}; }, memory);
}

}  // namespace

TEST_CASE("Stop is scheduled after Play even when earlier in the bank") {
    const auto bank = bank_with({{0x0102, 400}, {0x0403, 100}});
    REQUIRE(bank->error_count() == 0);
    const auto result = pick(*bank);
    REQUIRE(result.skipped_actions == 0);
    REQUIRE(result.voices.size() == 1);
    CHECK(result.voices[0].start == Approx(0.1));
    CHECK(result.voices[0].stop() == Approx(0.4));
}

TEST_CASE("v56 global Stop honors the all and all-except scopes") {
    const auto stop_all = legacy_stop_bank(0x1020, std::nullopt);
    const auto stop_except = legacy_stop_bank(0x1041, kSound);
    const auto stop_other = legacy_stop_bank(0x1040, kSound + 1);
    REQUIRE(stop_all->error_count() == 0);
    REQUIRE(stop_except->error_count() == 0);
    REQUIRE(stop_other->error_count() == 0);
    const auto stopped = pick(*stop_all);
    const auto exempt = pick(*stop_except);
    const auto other = pick(*stop_other);
    REQUIRE(stopped.voices.size() == 1);
    REQUIRE(exempt.voices.size() == 1);
    REQUIRE(other.voices.size() == 1);
    CHECK(stopped.voices.front().stop() == Approx(0.4));
    CHECK(exempt.voices.front().stop() == Approx(1.0));
    CHECK(other.voices.front().stop() == Approx(0.4));
}

TEST_CASE("Sampled random action delays set the actual voice start time") {
    const auto bank = bank_with({{0x0403, 200, -100, 100}});
    REQUIRE(bank->error_count() == 0);
    std::set<double> starts;
    for (int seed = 0; seed < 10; ++seed) {
        const auto result = pick(*bank, {}, static_cast<std::uint32_t>(seed));
        REQUIRE(result.voices.size() == 1);
        CHECK(result.voices[0].start >= 0.1);
        CHECK(result.voices[0].start <= 0.3);
        starts.insert(result.voices[0].start);
    }
    CHECK(starts.size() > 1);
}

TEST_CASE("Pause and Resume preserve the source cursor and remaining duration") {
    const auto bank = bank_with({{0x0403}, {0x0202, 200}, {0x0302, 600}});
    REQUIRE(bank->error_count() == 0);
    const auto result = pick(*bank);
    REQUIRE(result.skipped_actions == 0);
    REQUIRE(result.voices.size() == 2);
    CHECK(result.voices[0].stop() == Approx(0.2));
    CHECK(result.voices[1].start == Approx(0.6));
    CHECK(result.voices[1].offset == Approx(0.2));
    CHECK(result.voices[1].stop() == Approx(1.4));
}

TEST_CASE("Seek snaps to the nearest media cue marker") {
    const auto bank = bank_with({{0x0403}, {0x1E02, 400, 0, 0, 600.f, true}});
    REQUIRE(bank->error_count() == 0);
    const auto result = pick(*bank, {0.25, 0.8});
    REQUIRE(result.skipped_actions == 0);
    REQUIRE(result.voices.size() == 2);
    CHECK(result.voices[0].stop() == Approx(0.4));
    CHECK(result.voices[1].start == Approx(0.4));
    CHECK(result.voices[1].offset == Approx(0.8));
    CHECK(result.voices[1].stop() == Approx(0.6));
}

TEST_CASE("Delayed SetGameParameter changes the curve of a voice already playing") {
    const auto bank = bank_with({{0x0403}, {0x1302, 400}}, true);
    REQUIRE(bank->error_count() == 0);
    const wwiser::Root* banks[] = {bank.get()};
    const wwiser::Hierarchy hierarchy(banks);
    const auto* sound = hierarchy.object(kSound);
    REQUIRE(sound);
    const auto rtpcs = read_rtpcs(node_base(*sound).object("InitialRTPC"));
    REQUIRE(rtpcs.size() == 1);
    CHECK(rtpcs.front().param == "Volume");
    const auto result = pick(*bank);
    REQUIRE(result.skipped_actions == 0);
    REQUIRE(result.voices.size() == 1);
    CHECK(result.voices[0].volume_db == Approx(0));
    CHECK(curve_value(result.voices[0].volume, 0.2) == Approx(0));
    CHECK(curve_value(result.voices[0].volume, 0.8) == Approx(-12));
    CHECK(result.set.parameters.at(kParameter) == Approx(1));
}

TEST_CASE("Delayed SetGameParameter reaches voices scheduled by a continuous sequence") {
    BankBuilder hirc;
    hirc.u32(5);
    BankBuilder event;
    event.u32(1001).u8(2).u32(2002).u32(2003);
    object(hirc, 0x04, event);
    BankBuilder play;
    play.u32(2002).u16(0x0403).u32(3003).u8(0).u8(0).u8(0).u8(4).u32(1);
    object(hirc, 0x03, play);
    add_action(hirc, 2003, {0x1302, 400});

    BankBuilder container;
    container.u32(3003);
    node_base_params(container, 0);
    container.u16(2).u16(0).u16(0).u32(0).u32(0).u32(0);
    container.u16(0).u8(0).u8(0).u8(1).u8(8);  // continuous sequence
    container.u32(1).u32(kSound).u16(1).u32(kSound).u32(50000);
    object(hirc, 0x05, container);
    add_sound(hirc, true, false);

    BankBuilder bank_bytes;
    bank_bytes.chunk("BKHD", bank_header_v135(1)).chunk("HIRC", hirc);
    const auto bank = wwiser::parse_bank(bank_bytes.data(), "sequence-rtpc.bnk");
    REQUIRE(bank->error_count() == 0);
    const auto result = pick(*bank);
    REQUIRE(result.voices.size() == 2);
    const auto& first = result.voices[0];
    const auto& second = result.voices[1];
    CHECK(first.volume_db + curve_value(first.volume, 0.2) == Approx(0));
    CHECK(first.volume_db + curve_value(first.volume, 0.8) == Approx(-12));
    REQUIRE(second.start == Approx(1.0));
    CHECK(second.volume_db + curve_value(second.volume, second.start) == Approx(-12));
}

TEST_CASE("Delayed SetState updates the state volume of an existing voice") {
    const auto bank = bank_with({{0x0403}, {0x1202, 400}}, false, true);
    REQUIRE(bank->error_count() == 0);
    const auto result = pick(*bank);
    REQUIRE(result.skipped_actions == 0);
    REQUIRE(result.voices.size() == 1);
    CHECK(result.voices.front().volume_db == Approx(0));
    CHECK(curve_value(result.voices.front().volume, 0.2) == Approx(0));
    CHECK(curve_value(result.voices.front().volume, 0.8) == Approx(-9));
    CHECK(result.set.states.at(6006) == 2);
}

TEST_CASE("Deleting a variant distinguishes removed objects from targets outside the workspace") {
    Workspace workspace;
    LoadBatch batch;
    batch.banks.push_back(
        {{"references.bnk", ".", FileKind::Bank}, wwiser::parse_bank(event_to_media_bank().data(), "references.bnk")});
    workspace.add(std::move(batch));
    const auto object = [&](std::int64_t id) -> const wwiser::Object& { return *workspace.hierarchy().object(id); };
    const auto target = [&] { return wwiser::find_field(object(2002), "idExt"); };
    const auto has_issue = [&](IssueKind kind, std::int64_t id) {
        return std::ranges::any_of(workspace.check(), [=](const Issue& issue) {
            return issue.kind == kind && (issue.found == id || issue.media == id);
        });
    };

    workspace.set_field(*target(), std::int64_t{9999});
    CHECK(has_issue(IssueKind::ObjectReferenceUnresolved, 9999));
    CHECK_FALSE(has_issue(IssueKind::RemovedObjectReferenced, 9999));

    BankBuilder hirc;
    hirc.u32(1);
    add_sound(hirc, false, false);
    BankBuilder external;
    external.chunk("BKHD", bank_header_v135(2)).chunk("HIRC", hirc);
    LoadBatch linked;
    auto other = wwiser::parse_bank(external.data(), "linked.bnk");
    auto* sound = wwiser::find_hirc_object(*other, kSound);
    REQUIRE(sound);
    wwiser::find_field(*sound, "ulID")->set_value(std::int64_t{9999});
    linked.banks.push_back({{"linked.bnk", ".", FileKind::Bank}, std::move(other)});
    workspace.add(std::move(linked));
    CHECK_FALSE(has_issue(IssueKind::ObjectReferenceUnresolved, 9999));
    const FileRef linked_bank{FileKind::Bank, 1};
    workspace.close(std::span(&linked_bank, 1));
    CHECK(has_issue(IssueKind::ObjectReferenceUnresolved, 9999));

    workspace.set_field(*target(), std::int64_t{4004});
    CHECK_FALSE(has_issue(IssueKind::ObjectReferenceUnresolved, 9999));

    const auto variant = workspace.add_variant(object(3003), object(4004), {'R', 'I', 'F', 'F'}, "variant.wem", {});
    REQUIRE(variant != 0);
    workspace.remove_variant(object(3003), object(4004), false);
    CHECK(has_issue(IssueKind::RemovedObjectReferenced, 4004));
    CHECK_FALSE(has_issue(IssueKind::ObjectReferenceUnresolved, 4004));
    CHECK(has_issue(IssueKind::UnusedMedia, 5005));
    CHECK_FALSE(has_issue(IssueKind::UnusedMedia, 6006));  // already unused in the original bank
    REQUIRE(workspace.locate_media(5005).size() == 1);
    REQUIRE(workspace.remove_unused_media({FileKind::Bank, 0}, 5005));
    CHECK(workspace.locate_media(5005).empty());
    CHECK_FALSE(has_issue(IssueKind::UnusedMedia, 5005));
    REQUIRE(workspace.undo());
    CHECK(has_issue(IssueKind::UnusedMedia, 5005));
    REQUIRE(workspace.redo());
    CHECK(workspace.locate_media(5005).empty());
}

TEST_CASE("Removing a selected package WEM can be undone") {
    BankBuilder package;
    package.tag("AKPK").u32(60).u32(1).u32(0).u32(0).u32(44);
    package.u32(2).u32(5005).u32(16).u32(4).u32(5).u32(0);
    package.u32(5006).u32(16).u32(4).u32(6).u32(0);
    package.zeros(12).tag("RIFF").zeros(12).tag("RIFF");
    Workspace workspace;
    LoadBatch batch;
    batch.packages.push_back(
        {{"media.pck", ".", FileKind::Package}, std::make_unique<wwiser::Package>(package.data())});
    workspace.add(std::move(batch));

    const FileRef file{FileKind::Package, 0};
    const std::vector<std::uint8_t> riff{'R', 'I', 'F', 'F'};
    REQUIRE(workspace.remove_unused_media(file, 5005));
    CHECK(workspace.locate_media(5005).empty());
    CHECK(workspace.changed_files() == std::vector{file});
    REQUIRE(workspace.undo());
    const auto copies = workspace.locate_media(5005);
    REQUIRE(copies.size() == 1);
    CHECK(workspace.media_bytes(copies.front()) == riff);
    const auto* entry = workspace.packages().front().package->find(wwiser::PackageTable::Sounds, 5005);
    REQUIRE(entry);
    CHECK(entry->block_size == 16);
    REQUIRE(workspace.redo());
    CHECK(workspace.locate_media(5005).empty());
    REQUIRE(workspace.remove_unused_media(file, 5006));
    CHECK_FALSE(workspace.revert_blocker(0));
    workspace.revert(0);
    CHECK(workspace.locate_media(5005).size() == 1);
    CHECK(workspace.locate_media(5006).empty());
}
