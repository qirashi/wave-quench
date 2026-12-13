#include "core/event_pick.h"
#include "core/music.h"
#include "core/rtpc.h"

#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include "../external/wwiserlib/tests/bank_builder.h"
#include "../external/wwiserlib/tests/sample_banks.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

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
