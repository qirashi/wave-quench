#include "core/event_pick.h"
#include "core/bank_view.h"
#include "core/music.h"
#include "core/music_sync.h"
#include "core/rtpc.h"
#include "core/states.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include "../external/wwiserlib/tests/bank_builder.h"
#include "../external/wwiserlib/tests/sample_banks.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <bit>
#include <filesystem>
#include <memory>
#include <set>
#include <vector>

namespace {

using namespace wq;

BankBuilder make_bank(const BankBuilder& hirc, std::uint32_t bank_id = 1) {
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(bank_id)).chunk("HIRC", hirc);
    return bank;
}

BankBuilder make_legacy_bank(const BankBuilder& hirc, std::uint32_t version, std::uint32_t bank_id = 1) {
    BankBuilder header;
    header.u32(version).u32(bank_id).u32(0).u32(0);
    BankBuilder bank;
    bank.chunk("BKHD", header).chunk("HIRC", hirc);
    return bank;
}

void real(BankBuilder& data, float value) {
    data.u32(std::bit_cast<std::uint32_t>(value));
}

void append_hirc(BankBuilder& out, std::uint8_t type, const BankBuilder& payload) {
    out.u8(type).u32(static_cast<std::uint32_t>(payload.data().size()));
    for (std::uint8_t byte : payload.data()) {
        out.u8(byte);
    }
}

void state_definition(BankBuilder& hirc, std::uint32_t id, std::uint32_t version,
                      float volume, float lfe, float pitch, float lowpass,
                      std::uint8_t volume_meaning = 2, std::uint8_t lfe_meaning = 2,
                      std::uint8_t pitch_meaning = 2, std::uint8_t lowpass_meaning = 2) {
    BankBuilder data;
    data.u32(id);
    real(data, volume);
    real(data, lfe);
    real(data, pitch);
    real(data, lowpass);
    if (version <= 52) {
        data.u8(volume_meaning).u8(lfe_meaning).u8(pitch_meaning).u8(lowpass_meaning);
    }
    append_hirc(hirc, 0x01, data);
}

// v135 SoundInitialValues with the same base fields as the library fixture.
void sound(BankBuilder& hirc, std::uint32_t id, std::uint32_t parent, std::uint8_t loop_base = 1,
           std::int32_t loop_min = 0, std::int32_t loop_max = 0) {
    BankBuilder data;
    data.u32(id);
    data.u32(0x00040001).u8(0).u32(id + 1000).u32(4).u8(0);
    data.u8(0).u8(0).u8(0).u32(0).u32(parent).u8(0);
    data.u8(loop_base == 1 && loop_min == 0 && loop_max == 0 ? 0 : 1);
    if (loop_base != 1 || loop_min != 0 || loop_max != 0) {
        data.u8(0x3A).u32(loop_base);
    }
    data.u8(loop_min == 0 && loop_max == 0 ? 0 : 1);
    if (loop_min != 0 || loop_max != 0) {
        data.u8(0x3A).u32(static_cast<std::uint32_t>(loop_min)).u32(static_cast<std::uint32_t>(loop_max));
    }
    data.u8(0).u8(0).u32(0).u8(0).u32(0).u8(0).u8(0).u16(0).u8(0).u8(0).u16(0);
    hirc.u8(0x02).u32(static_cast<std::uint32_t>(data.data().size()));
    for (std::uint8_t byte : data.data()) {
        hirc.u8(byte);
    }
}

BankBuilder sequence_bank(std::uint16_t loops, std::uint16_t mod_min, std::uint16_t mod_max) {
    BankBuilder hirc;
    hirc.u32(2);
    BankBuilder container;
    container.u32(3003);
    node_base_params(container, 0);
    container.u16(loops).u16(mod_min).u16(mod_max);
    container.u32(0).u32(0).u32(0);
    container.u16(0).u8(0).u8(0).u8(1).u8(8);  // sequence, continuous
    container.u32(1).u32(4004).u16(1).u32(4004).u32(50000);
    hirc.u8(0x05).u32(static_cast<std::uint32_t>(container.data().size()));
    for (std::uint8_t byte : container.data()) {
        hirc.u8(byte);
    }
    sound(hirc, 4004, 3003);
    return make_bank(hirc);
}

Pick preview(const wwiser::Root& bank, std::int64_t start, PickMemory& memory) {
    const wwiser::Root* banks[] = {&bank};
    const wwiser::Hierarchy hierarchy(banks);
    const auto* object = hierarchy.object(start);
    REQUIRE(object);
    return pick_sound(hierarchy, *object, {}, [](std::int64_t) -> std::optional<MediaTime> {
        return MediaTime{0.25, std::nullopt};
    }, memory);
}

}  // namespace

TEST_CASE("ordinary sound Loop randomizer changes its repeat count") {
    BankBuilder hirc;
    hirc.u32(1);
    sound(hirc, 4004, 0, 3, -1, 1);
    const auto root = wwiser::parse_bank(make_bank(hirc).data(), "loop.bnk");
    REQUIRE(root->error_count() == 0);
    const wwiser::Root* banks[] = {root.get()};
    const wwiser::Hierarchy hierarchy(banks);
    const auto* source = hierarchy.object(4004);
    REQUIRE(source);
    const auto params = node_base(*source).object("NodeInitialParams");
    const auto props = bank_props(params);
    const auto ranges = bank_ranges(params);
    REQUIRE(props.size() == 1);
    REQUIRE(ranges.size() == 1);
    CHECK(props.front().name == "Loop");
    CHECK(props.front().value == 3);
    CHECK(ranges.front().name == "Loop");
    // The negative offset uses the AkPropValue integer union; its floating
    // interpretation is NaN, so callers must read the raw bits.
    CHECK(union_int(ranges.front().min_bits) == -1);
    CHECK(union_int(ranges.front().max_bits) == 1);

    PickMemory memory;
    memory.random.seed(42);
    std::set<int> observed;
    for (int i = 0; i < 80; ++i) {
        const auto result = preview(*root, 4004, memory);
        REQUIRE(result.voices.size() == 1);
        CHECK(result.voices.front().plays >= 2);
        CHECK(result.voices.front().plays <= 4);
        observed.insert(result.voices.front().plays);
    }
    CHECK(observed == std::set<int>{2, 3, 4});
}

TEST_CASE("continuous sequence loop modifiers control its number of rounds") {
    const auto root = wwiser::parse_bank(sequence_bank(4, static_cast<std::uint16_t>(-1), 1).data(), "seq.bnk");
    REQUIRE(root->error_count() == 0);

    PickMemory memory;
    memory.random.seed(13);
    std::set<std::size_t> observed;
    for (int i = 0; i < 80; ++i) {
        const auto result = preview(*root, 3003, memory);
        CHECK(result.voices.size() >= 3);
        CHECK(result.voices.size() <= 5);
        observed.insert(result.voices.size());
    }
    CHECK(observed == std::set<std::size_t>{3, 4, 5});
}

TEST_CASE("hierarchy resolves action targets from a second bank") {
    BankBuilder event_hirc;
    event_hirc.u32(2);
    event_hirc.u8(0x04).u32(9).u32(1001).u8(1).u32(2002);
    event_hirc.u8(0x03).u32(18).u32(2002).u16(0x0403);
    event_hirc.u32(4004).u8(0).u8(0).u8(0).u8(0x04).u32(1);
    BankBuilder sound_hirc;
    sound_hirc.u32(1);
    sound(sound_hirc, 4004, 0);
    const auto event_root = wwiser::parse_bank(make_bank(event_hirc, 1).data(), "event.bnk");
    const auto sound_root = wwiser::parse_bank(make_bank(sound_hirc, 2).data(), "sound.bnk");
    REQUIRE(event_root->error_count() == 0);
    REQUIRE(sound_root->error_count() == 0);
    const wwiser::Root* banks[] = {event_root.get(), sound_root.get()};
    const wwiser::Hierarchy hierarchy(banks);
    REQUIRE(hierarchy.events().size() == 1);
    const auto actions = hierarchy.actions(*hierarchy.events().front());
    REQUIRE(actions.size() == 1);
    const auto* target = hierarchy.target(*actions.front());
    REQUIRE(target);
    CHECK(&target->root() == sound_root.get());
    CHECK(wwiser::Hierarchy::id(*target) == 4004);
}

TEST_CASE("v52 independent state values use their assigned normal property as the base") {
    BankBuilder hirc;
    hirc.u32(1);
    state_definition(hirc, 7001, 52, -6.0f, 4.0f, 210.0f, 8.0f, 1, 1, 2, 0);
    const auto root = wwiser::parse_bank(make_legacy_bank(hirc, 52).data(), "states52.bnk");
    REQUIRE(root->error_count() == 0);
    const wwiser::Root* banks[] = {root.get()};
    const wwiser::Hierarchy hierarchy(banks);
    const auto* state = hierarchy.object(7001);
    REQUIRE(state);
    const auto values = read_state_values(NodeView(state));
    REQUIRE(values.size() == 3);
    CHECK(values[0].param == "Volume");
    CHECK(values[0].independent);
    CHECK(values[1].param == "LFE");
    CHECK(values[1].independent);
    CHECK(values[2].param == "Pitch");
    CHECK_FALSE(values[2].independent);
    CHECK(values[2].offset() == 210.0);
    StateAssignment assignment;
    assignment.values_id = 7001;
    const auto resolved = state_values(assignment, hierarchy);
    REQUIRE(resolved);
    REQUIRE(resolved->size() == 3);
    CHECK((*resolved)[0].offset() == -6.0);
    CHECK((*resolved)[1].offset() == 4.0);
}

TEST_CASE("v56 state values are offsets without independent-value flags") {
    BankBuilder hirc;
    hirc.u32(1);
    state_definition(hirc, 7002, 56, -3.0f, 1.0f, 70.0f, 20.0f);
    const auto root = wwiser::parse_bank(make_legacy_bank(hirc, 56).data(), "states56.bnk");
    REQUIRE(root->error_count() == 0);
    const wwiser::Root* banks[] = {root.get()};
    const wwiser::Hierarchy hierarchy(banks);
    const auto* state = hierarchy.object(7002);
    REQUIRE(state);
    const auto values = read_state_values(NodeView(state));
    REQUIRE(values.size() == 4);
    CHECK(values[0].offset() == -3.0);
    CHECK(values[1].offset() == 1.0);
    CHECK(values[2].offset() == 70.0);
    CHECK(values[3].offset() == 20.0);
    for (const StateValue& value : values) {
        CHECK_FALSE(value.independent);
    }
}

TEST_CASE("v52 state values prefer a CAkState definition from the owner's bank") {
    BankBuilder first_hirc;
    first_hirc.u32(1);
    state_definition(first_hirc, 7003, 52, -3.0f, 0.0f, 0.0f, 0.0f, 2, 0, 0, 0);
    BankBuilder second_hirc;
    second_hirc.u32(1);
    state_definition(second_hirc, 7003, 52, -9.0f, 0.0f, 0.0f, 0.0f, 2, 0, 0, 0);
    const auto first = wwiser::parse_bank(make_legacy_bank(first_hirc, 52, 1).data(), "first.bnk");
    const auto second = wwiser::parse_bank(make_legacy_bank(second_hirc, 52, 2).data(), "second.bnk");
    REQUIRE(first->error_count() == 0);
    REQUIRE(second->error_count() == 0);
    const wwiser::Root* banks[] = {first.get(), second.get()};
    const wwiser::Hierarchy hierarchy(banks);
    const auto* second_state = hierarchy.objects().back();
    REQUIRE(second_state);
    StateAssignment assignment;
    assignment.values_id = 7003;
    assignment.legacy_params = NodeView(second_state).object("StateInitialValues").object("AkStdParameters");
    REQUIRE(assignment.legacy_params);
    const auto resolved = state_values(assignment, hierarchy);
    REQUIRE(resolved);
    REQUIRE(resolved->size() == 1);
    CHECK(resolved->front().offset() == -9.0);
    assignment.legacy_params = {};
    const auto fallback = state_values(assignment, hierarchy);
    REQUIRE(fallback);
    REQUIRE(fallback->size() == 1);
    CHECK(fallback->front().offset() == -3.0);
}

TEST_CASE("Lakville Stop action resolves its target from ui_buttons_tasks", "[testdata]") {
    namespace fs = std::filesystem;
    const fs::path data = WQ_WWISER_WOTB_DIR;
    const fs::path lakville = data / "music_maps_america_lakville.bnk";
    const fs::path tasks = data / "ui_buttons_tasks.bnk";
    if (!fs::is_regular_file(lakville) || !fs::is_regular_file(tasks)) {
        SKIP("Lakville and ui_buttons_tasks banks not installed in " << data.string());
    }
    const auto source = wwiser::parse_bank_file(lakville);
    const auto targets = wwiser::parse_bank_file(tasks);
    REQUIRE(source->error_count() == 0);
    REQUIRE(targets->error_count() == 0);
    const wwiser::Root* banks[] = {source.get(), targets.get()};
    const wwiser::Hierarchy hierarchy(banks);
    const wwiser::Object* stop = hierarchy.object(141034217);
    REQUIRE(stop);
    CHECK(&stop->root() == source.get());
    CHECK(stop->name() == "CAkActionStop");
    const wwiser::Object* target = hierarchy.target(*stop);
    REQUIRE(target);
    CHECK(&target->root() == targets.get());
    CHECK(wwiser::Hierarchy::id(*target) == 251988040);
}

TEST_CASE("curve_ratio applies Wwise polynomials for bank versions 135 and above") {
    using Catch::Approx;
    const CurveShape shapes[] = {CurveShape::Sine, CurveShape::InvSCurve, CurveShape::SCurve, CurveShape::SineRecip};
    for (const CurveShape shape : shapes) {
        const double exact = curve_ratio(shape, 0.35);
        CHECK(curve_ratio(shape, 0.35, 0) == Approx(exact));
        CHECK(curve_ratio(shape, 0.35, 120) == Approx(exact));

        const double v135 = curve_ratio(shape, 0.35, 135);
        const double v150 = curve_ratio(shape, 0.35, 150);
        for (const std::uint32_t ver : {140u, 145u, 146u, 150u, 152u}) {
            CHECK(curve_ratio(shape, 0.35, ver) == Approx(v150));
        }
        if (shape != CurveShape::SCurve) {
            CHECK(v135 == Approx(v150));
        }
    }
    // SCurve polynomial near t=0.99 slightly exceeds 1.0: unclamped on <=135, clamped on >135.
    const double s_v135 = curve_ratio(CurveShape::SCurve, 0.99, 135);
    const double s_v140 = curve_ratio(CurveShape::SCurve, 0.99, 140);
    const double s_v150 = curve_ratio(CurveShape::SCurve, 0.99, 150);
    const double s_v152 = curve_ratio(CurveShape::SCurve, 0.99, 152);
    CHECK(s_v135 >= s_v140);
    CHECK(s_v140 <= 1.0);
    CHECK(s_v140 == Approx(s_v150));
    CHECK(s_v150 == Approx(s_v152));
}

TEST_CASE("read_obs_occ_curves propagates bank_version on v135 and v150 ENVS chunks") {
    auto build_envs_bank = [](std::uint32_t version) {
        BankBuilder envs;
        for (int i = 0; i < 2; ++i) {
            for (int j = 0; j < 3; ++j) {
                envs.u8(1).u8(0).u16(2);  // enabled, linear scaling, 2 points
                real(envs, 0.0f);
                real(envs, 0.0f);
                envs.u32(4);
                real(envs, 100.0f);
                real(envs, -12.0f);
                envs.u32(4);
            }
        }
        BankBuilder bkhd;
        bkhd.u32(version).u32(1).u32(0).u32(0).u32(0);
        if (version >= 145) {
            bkhd.u32(0).zeros(16);  // dwSoundBankType, abyBankHash
        }
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("ENVS", envs);
        return wwiser::parse_bank(bank.data(), "envs.bnk");
    };
    for (const std::uint32_t version : {135u, 150u}) {
        const auto root = build_envs_bank(version);
        REQUIRE(root->error_count() == 0);
        const auto curves = read_obs_occ_curves(NodeView(wwiser::find_object(*root, "EnvSettingsChunk")));
        REQUIRE(curves.size() == 6);
        for (const auto& c : curves) {
            CHECK(c.curve.bank_version == version);
        }
    }
}

TEST_CASE("next_sync_ms respects beat_value for bank versions 135 and above") {
    using Catch::Approx;
    MusicSegmentInfo segment;
    segment.duration_ms = 3000;
    segment.cues = {{entry_cue_id(), 0, ""}, {exit_cue_id(), 3000, ""}};

    auto next_beat = [&](std::uint32_t bank_version) {
        MusicMeter meter;
        meter.tempo = 120;
        meter.beats_per_bar = 6;
        meter.beat_value = 8;
        meter.bank_version = bank_version;
        return next_sync_ms(segment, meter, static_cast<std::int64_t>(MusicSync::NextBeat), 0, 1);
    };

    REQUIRE(next_beat(0).has_value());
    CHECK(*next_beat(0) == Approx(500.0));
    for (const std::uint32_t ver : {135u, 145u, 154u, 172u}) {
        const auto beat = next_beat(ver);
        REQUIRE(beat.has_value());
        CHECK(*beat == Approx(250.0));
    }
}
