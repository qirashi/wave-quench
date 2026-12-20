#include "core/event_pick.h"
#include "core/files.h"
#include "core/mod_project.h"
#include "core/music.h"
#include "core/rtpc.h"
#include "core/workspace.h"
#include "core/zip_archive.h"

#include <wwiser/finder.h>
#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include "../external/wwiserlib/tests/bank_builder.h"
#include "../external/wwiserlib/tests/sample_banks.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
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

namespace {

BankBuilder bank_header_with_lang(std::uint32_t version, std::uint32_t bank_id, std::uint32_t lang) {
    BankBuilder body;
    body.u32(version).u32(bank_id).u32(lang).u32(16).u32(0);
    return body;
}

void node_base_params_v140(BankBuilder& b, std::uint32_t parent_id) {
    b.u8(0).u8(0);                     // NodeInitialFxParams: no override, no effects
    b.u8(0).u8(0);                     // NodeInitialMetadataParams (v140+)
    b.u8(0);                           // bOverrideAttachmentParams
    b.u32(0).u32(parent_id);           // OverrideBusId, DirectParentID
    b.u8(0);                           // priority bits
    b.u8(0).u8(0);                     // empty prop bundles
    b.u8(0);                           // PositioningParams: no override
    b.u8(0).u32(0);                    // AuxParams, reflectionsAuxBus
    b.u8(0).u8(0).u16(0).u8(0).u8(0);  // AdvSettingsParams
    b.u8(0).u8(0);                     // StateChunk: no props, no groups
    b.u16(0);                          // InitialRTPC
}

void add_sound_object(BankBuilder& hirc, std::uint32_t sound_id, std::uint32_t plugin_id, std::uint32_t media_id,
                      std::uint32_t parent_id = 3003, std::uint8_t stream_type = 0, bool v140 = false) {
    BankBuilder sound;
    sound.u32(sound_id).u32(plugin_id).u8(stream_type);
    sound.u32(media_id).u32(4).u8(0);  // AkMediaInformation
    if ((plugin_id & 0x0F) == 2) {
        sound.u32(0);  // empty source plugin params
    }
    if (v140) {
        node_base_params_v140(sound, parent_id);
    } else {
        node_base_params(sound, parent_id);
    }
    object(hirc, 0x02, sound);
}

void add_didx_data(BankBuilder& bank, std::initializer_list<std::uint32_t> ids) {
    BankBuilder didx;
    BankBuilder data;
    std::uint32_t offset = 0;
    for (const auto id : ids) {
        didx.u32(id).u32(offset).u32(4);
        data.tag("RIFF").zeros(12);
        offset += 16;
    }
    bank.chunk("DIDX", didx).chunk("DATA", data);
}

void add_fx_base_media(BankBuilder& body, std::uint32_t ir_id) {
    body.u32(0x00660003).u32(0);            // fxID (Convolution Reverb), empty plugin params
    body.u8(1).u8(0).u32(ir_id);            // uNumBankData = 1, AkMediaMap(index=0, sourceId=ir_id)
    body.u16(0).u8(0).u8(0).u16(0);         // InitialRTPC, StateChunk, numValues
}

BankBuilder simple_bank(std::uint32_t bank_id, std::uint32_t sound_id, std::uint32_t media_id,
                        std::uint32_t lang = 393239870, std::uint32_t version = 135,
                        std::uint8_t stream_type = 2, bool with_didx = false) {
    BankBuilder hirc;
    hirc.u32(1);
    add_sound_object(hirc, sound_id, 0x00040001, media_id, 0, stream_type);
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_with_lang(version, bank_id, lang));
    if (with_didx) {
        add_didx_data(bank, {media_id});
    }
    bank.chunk("HIRC", hirc);
    return bank;
}

BankBuilder base_event_ranseq_sound_hirc(std::uint32_t media_id, std::uint32_t extra_count = 0,
                                         std::uint32_t plugin_id = 0x00040001, bool v140 = false) {
    BankBuilder hirc;
    hirc.u32(4 + extra_count);
    BankBuilder event;
    event.u32(1001).u8(1).u32(2002);
    object(hirc, 0x04, event);
    BankBuilder action;
    action.u32(2002).u16(0x0403).u32(3003).u8(0).u8(0).u8(0).u8(0x04).u32(1);
    object(hirc, 0x03, action);
    BankBuilder cntr;
    cntr.u32(3003);
    if (v140) {
        node_base_params_v140(cntr, 0);
    } else {
        node_base_params(cntr, 0);
    }
    cntr.u16(0).u16(0).u16(0).u32(0).u32(0).u32(0);
    cntr.u16(0).u8(0).u8(0).u8(0).u8(0);
    cntr.u32(1).u32(4004).u16(1).u32(4004).u32(50000);
    object(hirc, 0x05, cntr);
    add_sound_object(hirc, 4004, plugin_id, media_id, 3003, 0, v140);
    return hirc;
}

struct PakEntryData {
    std::uint32_t id = 0;
    std::uint32_t language_id = 0;
    std::vector<std::uint8_t> bytes;
};

std::vector<std::uint8_t> build_akpk(const std::vector<std::pair<std::uint32_t, std::string>>& languages,
                                     const std::vector<PakEntryData>& banks,
                                     const std::vector<PakEntryData>& sounds) {
    BankBuilder lang_map;
    if (!languages.empty()) {
        lang_map.u32(static_cast<std::uint32_t>(languages.size()));
        std::uint32_t text_offset = static_cast<std::uint32_t>(4 + languages.size() * 8);
        std::vector<std::uint8_t> strings;
        for (const auto& [id, name] : languages) {
            lang_map.u32(text_offset + static_cast<std::uint32_t>(strings.size())).u32(id);
            strings.insert(strings.end(), name.begin(), name.end());
            strings.push_back(0);
        }
        for (const auto b : strings) {
            lang_map.u8(b);
        }
    }
    const auto table_size = [](const std::vector<PakEntryData>& entries) -> std::uint32_t {
        return entries.empty() ? 0u : static_cast<std::uint32_t>(4 + entries.size() * 20);
    };
    const std::uint32_t langs_sz = static_cast<std::uint32_t>(lang_map.data().size());
    const std::uint32_t banks_sz = table_size(banks);
    const std::uint32_t sounds_sz = table_size(sounds);
    const std::uint32_t header_size = 0x14 + langs_sz + banks_sz + sounds_sz;
    const std::uint32_t data_start = 8 + header_size;

    std::vector<std::uint8_t> payload;
    const auto write_table = [&](const std::vector<PakEntryData>& entries) {
        BankBuilder table;
        if (entries.empty()) {
            return table;
        }
        table.u32(static_cast<std::uint32_t>(entries.size()));
        for (const auto& entry : entries) {
            while (payload.size() % 16 != 0) {
                payload.push_back(0);
            }
            const auto offset = data_start + static_cast<std::uint32_t>(payload.size());
            payload.insert(payload.end(), entry.bytes.begin(), entry.bytes.end());
            table.u32(entry.id)
                .u32(1)
                .u32(static_cast<std::uint32_t>(entry.bytes.size()))
                .u32(offset)
                .u32(entry.language_id);
        }
        return table;
    };

    const auto banks_table = write_table(banks);
    const auto sounds_table = write_table(sounds);

    BankBuilder pkg;
    pkg.tag("AKPK").u32(header_size).u32(1).u32(langs_sz).u32(banks_sz).u32(sounds_sz).u32(0);
    for (const auto b : lang_map.data()) {
        pkg.u8(b);
    }
    for (const auto b : banks_table.data()) {
        pkg.u8(b);
    }
    for (const auto b : sounds_table.data()) {
        pkg.u8(b);
    }
    for (const auto b : payload) {
        pkg.u8(b);
    }
    return pkg.data();
}

struct TempDir {
    std::filesystem::path path;

    TempDir() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / ("wq-ref-test-" + std::to_string(stamp));
        std::filesystem::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
};

bool has_issue(const Workspace& workspace, IssueKind kind, std::int64_t id) {
    return std::ranges::any_of(workspace.check(), [=](const Issue& issue) {
        return issue.kind == kind && (issue.found == id || issue.media == id);
    });
}

bool has_unused_in(const Workspace& workspace, std::int64_t id, FileRef file, std::uint32_t language = 0) {
    return std::ranges::any_of(workspace.check(), [=](const Issue& issue) {
        return issue.kind == IssueKind::UnusedMedia && issue.media == id && issue.unused_media &&
               issue.unused_media->file == file && issue.unused_media->language == language;
    });
}

}  // namespace

TEST_CASE("FX ShareSet and AudioDevice AkMediaMap IRs keep media alive") {
    for (const bool audio_device : {false, true}) {
        CAPTURE(audio_device);
        BankBuilder hirc = base_event_ranseq_sound_hirc(5005, 1, 0x00040001, audio_device);
        BankBuilder fx;
        fx.u32(7001);
        add_fx_base_media(fx, 5005);
        if (audio_device) {
            fx.u8(0);  // CAkEffectSlots uNumFx = 0
        }
        object(hirc, audio_device ? 0x15 : 0x10, fx);

        BankBuilder bank;
        bank.chunk("BKHD", bank_header_with_lang(audio_device ? 140 : 135, 1, 393239870));
        add_didx_data(bank, {5005, 6006});
        bank.chunk("HIRC", hirc);

        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back({{"fx.bnk", ".", FileKind::Bank}, wwiser::parse_bank(bank.data(), "fx.bnk")});
        workspace.add(std::move(batch));
        REQUIRE(workspace.banks().front().root->error_count() == 0);
        REQUIRE(workspace.media_owners(5005).size() == 2);

        const auto* cntr = workspace.hierarchy().object(3003);
        const auto* sound = workspace.hierarchy().object(4004);
        workspace.add_variant(*cntr, *sound, {'R', 'I', 'F', 'F'}, "v.wem", {});
        workspace.remove_variant(*workspace.hierarchy().object(3003), *workspace.hierarchy().object(4004), false);

        CHECK(workspace.media_owners(5005).size() == 1);
        CHECK_FALSE(has_issue(workspace, IssueKind::UnusedMedia, 5005));
        CHECK_FALSE(workspace.remove_unused_media({FileKind::Bank, 0}, 5005));

        const auto* fx_obj = workspace.hierarchy().object(7001);
        REQUIRE(fx_obj);
        auto* source_id = wwiser::find_field(*fx_obj, "sourceId");
        REQUIRE(source_id);
        workspace.set_field(*source_id, std::int64_t{6006});
        CHECK(workspace.media_owners(5005).empty());
        CHECK(has_issue(workspace, IssueKind::UnusedMedia, 5005));
        CHECK(workspace.remove_unused_media({FileKind::Bank, 0}, 5005));
    }
}

TEST_CASE("Non-codec source plugin media is treated as referenced") {
    BankBuilder hirc = base_event_ranseq_sound_hirc(5005, 1);
    add_sound_object(hirc, 4005, 0x00650002, 5005, 0);

    BankBuilder bank;
    bank.chunk("BKHD", bank_header_with_lang(135, 1, 393239870));
    add_didx_data(bank, {5005, 6006});
    bank.chunk("HIRC", hirc);

    Workspace workspace;
    LoadBatch batch;
    batch.banks.push_back({{"src.bnk", ".", FileKind::Bank}, wwiser::parse_bank(bank.data(), "src.bnk")});
    workspace.add(std::move(batch));
    REQUIRE(workspace.banks().front().root->error_count() == 0);
    REQUIRE(workspace.media_owners(5005).size() == 2);

    workspace.add_variant(*workspace.hierarchy().object(3003), *workspace.hierarchy().object(4004),
                          {'R', 'I', 'F', 'F'}, "v.wem", {});
    workspace.remove_variant(*workspace.hierarchy().object(3003), *workspace.hierarchy().object(4004), false);

    CHECK_FALSE(has_issue(workspace, IssueKind::UnusedMedia, 5005));
    CHECK_FALSE(workspace.remove_unused_media({FileKind::Bank, 0}, 5005));

    const auto* plugin_sound = workspace.hierarchy().object(4005);
    REQUIRE(plugin_sound);
    auto* source_id = wwiser::find_field(*plugin_sound, "sourceID");
    REQUIRE(source_id);
    workspace.set_field(*source_id, std::int64_t{6006});
    CHECK(has_issue(workspace, IssueKind::UnusedMedia, 5005));
    CHECK(workspace.remove_unused_media({FileKind::Bank, 0}, 5005));
}

TEST_CASE("Legacy v112 uFileID different from sourceID keeps media alive") {
    BankBuilder hirc;
    hirc.u32(1);
    BankBuilder sound;
    sound.u32(4004).u32(0x00040001).u8(0);  // CAkSound, Vorbis, Data/bnk
    sound.u32(4001).u32(5005).u32(0).u32(4).u8(0);  // sourceID=4001, uFileID=5005, uFileOffset=0, size=4, bits=0
    sound.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);    // fx, attachment, bus, parent, priority
    sound.u8(0).u8(0).u8(0).u8(0);                  // prop bundles, positioning, aux
    sound.u8(0).u8(0).u16(0).u8(0).u8(0);           // adv settings
    sound.u32(0).u16(0);                            // StateChunk (u32 in v112), InitialRTPC
    object(hirc, 0x02, sound);

    BankBuilder bank;
    bank.chunk("BKHD", bank_header_with_lang(112, 1, 0));
    add_didx_data(bank, {5005, 6006});
    bank.chunk("HIRC", hirc);

    Workspace workspace;
    LoadBatch batch;
    batch.banks.push_back({{"v112.bnk", ".", FileKind::Bank}, wwiser::parse_bank(bank.data(), "v112.bnk")});
    workspace.add(std::move(batch));
    REQUIRE(workspace.banks().front().root->error_count() == 0);
    CHECK_FALSE(workspace.media_owners(5005).empty());
    CHECK_FALSE(workspace.remove_unused_media({FileKind::Bank, 0}, 5005));

    auto* file_id = wwiser::find_field(*workspace.hierarchy().object(4004), "uFileID");
    REQUIRE(file_id);
    workspace.set_field(*file_id, std::int64_t{6006});
    CHECK(workspace.media_owners(5005).empty());
    CHECK(has_issue(workspace, IssueKind::UnusedMedia, 5005));
    CHECK(workspace.remove_unused_media({FileKind::Bank, 0}, 5005));
}

TEST_CASE("CAkMusicTrack pPlaylist AkTrackSrcInfo keeps media alive") {
    BankBuilder hirc = base_event_ranseq_sound_hirc(5005, 1);
    BankBuilder track;
    track.u32(7003).u8(0);                                          // id, uFlags
    track.u32(0);                                                   // numSources = 0
    track.u32(1).u32(0).u32(5005).u32(0);                           // numPlaylistItem, trackID, sourceID, eventID
    track.u32(0).u32(0).u32(0).u32(0).u32(0).u32(0).u32(0).u32(0);  // fPlayAt, fBeginTrimOffset, fEndTrimOffset, fSrcDuration
    track.u32(1).u32(0);                                            // numSubTrack, numClipAutomationItem
    node_base_params(track, 0);
    track.u8(0).u32(0);  // eTrackType, iLookAheadTime
    object(hirc, 0x0B, track);

    BankBuilder bank;
    bank.chunk("BKHD", bank_header_with_lang(135, 1, 393239870));
    add_didx_data(bank, {5005, 6006});
    bank.chunk("HIRC", hirc);

    Workspace workspace;
    LoadBatch batch;
    batch.banks.push_back({{"music.bnk", ".", FileKind::Bank}, wwiser::parse_bank(bank.data(), "music.bnk")});
    workspace.add(std::move(batch));
    REQUIRE(workspace.banks().front().root->error_count() == 0);
    REQUIRE(workspace.media_owners(5005).size() == 2);

    workspace.add_variant(*workspace.hierarchy().object(3003), *workspace.hierarchy().object(4004),
                          {'R', 'I', 'F', 'F'}, "v.wem", {});
    workspace.remove_variant(*workspace.hierarchy().object(3003), *workspace.hierarchy().object(4004), false);

    CHECK_FALSE(has_issue(workspace, IssueKind::UnusedMedia, 5005));
    CHECK_FALSE(workspace.remove_unused_media({FileKind::Bank, 0}, 5005));
}

TEST_CASE("Unopened packed banks guard media cleanup while open packed copies do not") {
    const std::vector<std::uint8_t> riff{'R', 'I', 'F', 'F'};
    const auto open_bank = simple_bank(1, 4004, 5005);
    const auto unopened_bank = simple_bank(2, 4005, 5005);
    TempDir dir;
    const auto open_bank_path = dir.path / "open.bnk";
    write_bytes(open_bank_path, open_bank.data());

    {
        const auto pck = build_akpk({}, {{1, 0, open_bank.data()}, {2, 0, unopened_bank.data()}}, {{5005, 0, riff}});
        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back(
            {{open_bank_path, dir.path, FileKind::Bank}, wwiser::parse_bank(open_bank.data(), "open.bnk")});
        batch.packages.push_back({{"media.pck", ".", FileKind::Package}, std::make_unique<wwiser::Package>(pck)});
        workspace.add(std::move(batch));

        auto* source_id = wwiser::find_field(*workspace.hierarchy().object(4004), "sourceID");
        REQUIRE(source_id);
        workspace.set_field(*source_id, std::int64_t{6006});

        CHECK_FALSE(has_issue(workspace, IssueKind::UnusedMedia, 5005));
        CHECK_FALSE(workspace.remove_unused_media({FileKind::Package, 0}, 5005));

        const auto zip_path = dir.path / "test.wqmod";
        {
            ZipWriter writer(zip_path);
            writer.finish();
        }
        ZipReader reader(zip_path);
        ModProject project;
        ChangeRecord record;
        record.kind = RecordKind::UnusedMediaRemoved;
        record.file = ProjectFile{.path = "media.pck"};
        record.media = 5005;
        record.language = 0;
        project.changes.push_back(record);
        const auto results = apply_mod_project(workspace, project, reader, {});
        REQUIRE(results.size() == 1);
        CHECK(results.front().status == ApplyStatus::Skipped);
        CHECK(results.front().reason == ApplyReason::MediaStillUsed);
    }

    {
        // Only the open bank's own copy is inside the .pck: detaching from the open bank allows cleanup.
        const auto pck = build_akpk({}, {{1, 0, open_bank.data()}}, {{5005, 0, riff}});
        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back(
            {{open_bank_path, dir.path, FileKind::Bank}, wwiser::parse_bank(open_bank.data(), "open.bnk")});
        batch.packages.push_back({{"media.pck", ".", FileKind::Package}, std::make_unique<wwiser::Package>(pck)});
        workspace.add(std::move(batch));

        auto* source_id = wwiser::find_field(*workspace.hierarchy().object(4004), "sourceID");
        REQUIRE(source_id);
        workspace.set_field(*source_id, std::int64_t{6006});

        CHECK(has_unused_in(workspace, 5005, {FileKind::Package, 0}));
        CHECK(workspace.remove_unused_media({FileKind::Package, 0}, 5005));
    }
}

TEST_CASE("Unopened loose banks on disk protect referenced media") {
    TempDir dir;
    const auto bank_a_path = dir.path / "bank_a.bnk";
    const auto bank_b_path = dir.path / "bank_b.bnk";
    const auto pck_path = dir.path / "media.pck";

    BankBuilder hirc_a;
    hirc_a.u32(2);
    add_sound_object(hirc_a, 4004, 0x00040001, 5005, 0, 2);
    add_sound_object(hirc_a, 4005, 0x00040001, 5006, 0, 2);
    BankBuilder bank_a;
    bank_a.chunk("BKHD", bank_header_with_lang(135, 1, 393239870)).chunk("HIRC", hirc_a);
    const auto bank_b = simple_bank(2, 4010, 5005);
    const std::vector<std::uint8_t> riff{'R', 'I', 'F', 'F'};
    const auto pck = build_akpk({}, {}, {{5005, 0, riff}, {5006, 0, riff}});

    write_bytes(bank_a_path, bank_a.data());
    write_bytes(bank_b_path, bank_b.data());
    write_bytes(pck_path, pck);

    Workspace workspace;
    LoadBatch batch;
    batch.banks.push_back({{bank_a_path, dir.path, FileKind::Bank}, wwiser::parse_bank_file(bank_a_path)});
    batch.packages.push_back(
        {{pck_path, dir.path, FileKind::Package}, std::make_unique<wwiser::Package>(wwiser::Package::open(pck_path))});
    workspace.add(std::move(batch));

    workspace.set_field(*wwiser::find_field(*workspace.hierarchy().object(4004), "sourceID"), std::int64_t{6005});
    workspace.set_field(*wwiser::find_field(*workspace.hierarchy().object(4005), "sourceID"), std::int64_t{6006});

    CHECK_FALSE(has_issue(workspace, IssueKind::UnusedMedia, 5005));
    CHECK_FALSE(workspace.remove_unused_media({FileKind::Package, 0}, 5005));
    CHECK(has_unused_in(workspace, 5006, {FileKind::Package, 0}));
    CHECK(workspace.remove_unused_media({FileKind::Package, 0}, 5006));
}

TEST_CASE("Multi-language package unused checks respect voice language and bank language") {
    const auto en_hash = wwiser::fnv::hash("en");
    const auto ru_hash = wwiser::fnv::hash("ru");
    const std::vector<std::uint8_t> riff{'R', 'I', 'F', 'F'};
    const std::vector<std::pair<std::uint32_t, std::string>> langs{{0, "sfx"}, {1, "en"}, {2, "ru"}};

    // 1. SFX bank + selected voice_language = ru flags only ru.
    {
        const auto sfx_bank = simple_bank(1, 4004, 5005);
        const auto pck = build_akpk(langs, {}, {{5005, 1, riff}, {5005, 2, riff}});
        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back({{"sfx.bnk", ".", FileKind::Bank}, wwiser::parse_bank(sfx_bank.data(), "sfx.bnk")});
        batch.packages.push_back({{"voice.pck", ".", FileKind::Package}, std::make_unique<wwiser::Package>(pck)});
        workspace.add(std::move(batch));
        workspace.set_voice_language(ru_hash);

        workspace.set_field(*wwiser::find_field(*workspace.hierarchy().object(4004), "sourceID"), std::int64_t{6006});
        CHECK_FALSE(has_unused_in(workspace, 5005, {FileKind::Package, 0}, 1));
        CHECK(has_unused_in(workspace, 5005, {FileKind::Package, 0}, 2));
    }

    // 2. Both en and ru banks open: detaching from ru flags/removes only ru.
    {
        const auto en_bank = simple_bank(1, 4004, 5005, en_hash);
        const auto ru_bank = simple_bank(2, 4005, 5005, ru_hash);
        const auto pck = build_akpk(langs, {}, {{5005, 1, riff}, {5005, 2, riff}});
        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back({{"en.bnk", ".", FileKind::Bank}, wwiser::parse_bank(en_bank.data(), "en.bnk")});
        batch.banks.push_back({{"ru.bnk", ".", FileKind::Bank}, wwiser::parse_bank(ru_bank.data(), "ru.bnk")});
        batch.packages.push_back({{"voice.pck", ".", FileKind::Package}, std::make_unique<wwiser::Package>(pck)});
        workspace.add(std::move(batch));

        workspace.set_field(*wwiser::find_field(*workspace.hierarchy().object(4005), "sourceID"), std::int64_t{6006});
        CHECK_FALSE(has_unused_in(workspace, 5005, {FileKind::Package, 0}, 1));
        CHECK(has_unused_in(workspace, 5005, {FileKind::Package, 0}, 2));
        CHECK_FALSE(workspace.remove_unused_media({FileKind::Package, 0}, 5005, 1));
        CHECK(workspace.remove_unused_media({FileKind::Package, 0}, 5005, 2));
    }

    // 3. ru bank open, en bank unopened in .pck: detaching from ru allows removing ru and refuses en.
    {
        const auto en_bank = simple_bank(1, 4004, 5005, en_hash);
        const auto ru_bank = simple_bank(2, 4005, 5005, ru_hash);
        const auto pck = build_akpk(langs, {{1, 1, en_bank.data()}}, {{5005, 1, riff}, {5005, 2, riff}});
        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back({{"ru.bnk", ".", FileKind::Bank}, wwiser::parse_bank(ru_bank.data(), "ru.bnk")});
        batch.packages.push_back({{"voice.pck", ".", FileKind::Package}, std::make_unique<wwiser::Package>(pck)});
        workspace.add(std::move(batch));

        workspace.set_field(*wwiser::find_field(*workspace.hierarchy().object(4005), "sourceID"), std::int64_t{6006});
        CHECK_FALSE(has_unused_in(workspace, 5005, {FileKind::Package, 0}, 1));
        CHECK(has_unused_in(workspace, 5005, {FileKind::Package, 0}, 2));
        CHECK_FALSE(workspace.remove_unused_media({FileKind::Package, 0}, 5005, 1));
        CHECK(workspace.remove_unused_media({FileKind::Package, 0}, 5005, 2));
    }
}

TEST_CASE("Field reference issues survive subsequent structure edits") {
    // 1. sourceID change followed by add_property keeps UnusedMedia.
    {
        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back(
            {{"refs.bnk", ".", FileKind::Bank}, wwiser::parse_bank(event_to_media_bank().data(), "refs.bnk")});
        workspace.add(std::move(batch));

        workspace.set_field(*wwiser::find_field(*workspace.hierarchy().object(4004), "sourceID"), std::int64_t{6006});
        workspace.add_property(*workspace.hierarchy().object(4004), "Volume", -3.0);
        CHECK(has_issue(workspace, IssueKind::UnusedMedia, 5005));
    }

    // 2. DIDX MediaHeader/id edit followed by removing an earlier MediaHeader keeps RemovedMediaReferenced.
    {
        BankBuilder didx;
        didx.u32(6006).u32(0).u32(4);
        didx.u32(5005).u32(16).u32(4);
        BankBuilder data;
        data.tag("RIFF").zeros(12).tag("RIFF").zeros(12);
        BankBuilder bank;
        bank.chunk("BKHD", bank_header_with_lang(135, 1, 393239870))
            .chunk("DIDX", didx)
            .chunk("DATA", data)
            .chunk("HIRC", base_event_ranseq_sound_hirc(5005));

        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back({{"didx.bnk", ".", FileKind::Bank}, wwiser::parse_bank(bank.data(), "didx.bnk")});
        workspace.add(std::move(batch));

        const auto header_id = field_at(*workspace.banks().front().root,
                                        {std::nullopt, {"MediaIndex", "pLoadedMedia", "MediaHeader#1", "id"}});
        REQUIRE(header_id);
        workspace.set_field(header_id, std::int64_t{5009});
        REQUIRE(workspace.remove_unused_media({FileKind::Bank, 0}, 6006));
        CHECK(has_issue(workspace, IssueKind::RemovedMediaReferenced, 5005));
    }

    // 3. Action idExt edit followed by add_property keeps ObjectReferenceUnresolved until restored.
    {
        Workspace workspace;
        LoadBatch batch;
        batch.banks.push_back(
            {{"refs.bnk", ".", FileKind::Bank}, wwiser::parse_bank(event_to_media_bank().data(), "refs.bnk")});
        workspace.add(std::move(batch));

        workspace.set_field(*wwiser::find_field(*workspace.hierarchy().object(2002), "idExt"), std::int64_t{9999});
        workspace.add_property(*workspace.hierarchy().object(4004), "Volume", -3.0);
        CHECK(has_issue(workspace, IssueKind::ObjectReferenceUnresolved, 9999));

        workspace.set_field(*wwiser::find_field(*workspace.hierarchy().object(2002), "idExt"), std::int64_t{4004});
        CHECK_FALSE(has_issue(workspace, IssueKind::ObjectReferenceUnresolved, 9999));
    }
}
