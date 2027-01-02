#include "core/effects.h"
#include "core/files.h"
#include "core/loader.h"
#include "core/media_reader.h"
#include "core/parallel.h"
#include "core/rtpc.h"
#include "core/soundseed_air.h"
#include "core/states.h"
#include "core/workspace.h"
#include "project/project_schema.h"
#include "project/project_export.h"
#include "project/xml.h"

#include <wwiser/finder.h>
#include <wwiser/fnv.h>
#include <wwiser/parser.h>

#include "../external/wwiserlib/tests/bank_builder.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace wq;
using namespace wq::project;
namespace fs = std::filesystem;

struct TempDir {
    fs::path path;
    explicit TempDir(std::string_view name) : path(fs::temp_directory_path() / name) {
        std::error_code ignored;
        fs::remove_all(path, ignored);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

void write_raw(const fs::path& file, const std::vector<std::uint8_t>& bytes) {
    if (file.has_parent_path()) {
        fs::create_directories(file.parent_path());
    }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(out.good());
}

std::string read_text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void append_bytes(BankBuilder& builder, std::span<const std::uint8_t> bytes) {
    for (const std::uint8_t byte : bytes) {
        builder.u8(byte);
    }
}

void append_f32(BankBuilder& builder, float value) {
    builder.u32(std::bit_cast<std::uint32_t>(value));
}

void append_var(BankBuilder& builder, std::uint32_t value) {
    std::uint8_t bytes[5]{};
    int count = 0;
    bytes[count++] = static_cast<std::uint8_t>(value & 0x7F);
    while ((value >>= 7) != 0) {
        bytes[count++] = static_cast<std::uint8_t>(0x80 | (value & 0x7F));
    }
    for (int i = count - 1; i >= 0; --i) {
        builder.u8(bytes[i]);
    }
}

// Writes a v150 RTPC list containing the given ParamIDs.
void append_rtpcs_v150(BankBuilder& out, const std::vector<std::uint32_t>& param_ids, std::uint32_t rtpc_id = 1000) {
    out.u16(static_cast<std::uint16_t>(param_ids.size()));
    for (std::size_t i = 0; i < param_ids.size(); ++i) {
        out.u32(rtpc_id);                               // RTPCID
        out.u8(0);                                      // rtpcType = GameParameter
        out.u8(2);                                      // rtpcAccum = Additive
        append_var(out, param_ids[i]);                  // ParamID
        out.u32(static_cast<std::uint32_t>(2000 + i));  // rtpcCurveID
        out.u8(0);                                      // eScaling = None
        out.u16(2);                                     // ulSize
        append_f32(out, 0.0f);
        append_f32(out, 0.0f);
        out.u32(4);  // Linear
        append_f32(out, 1.0f);
        append_f32(out, 1.0f);
        out.u32(4);  // Linear
    }
}

// Writes a v150 StateChunk containing the given PropertyIds and one state assignment.
void append_states_v150(BankBuilder& out, const std::vector<std::uint32_t>& prop_ids, std::uint32_t group_id = 3000,
                        std::uint32_t state_id = 3001) {
    append_var(out, static_cast<std::uint32_t>(prop_ids.size()));
    for (const auto id : prop_ids) {
        append_var(out, id);
        out.u8(0);  // accumType
        out.u8(0);  // inDb
    }
    append_var(out, 1);  // pStateChunks count
    out.u32(group_id);
    out.u8(0);           // eStateSyncType
    append_var(out, 1);  // pStates count
    out.u32(state_id);
    out.u16(static_cast<std::uint16_t>(prop_ids.size()));  // AkPropBundle<float,unsigned short> cProps
    for (const auto id : prop_ids) {
        out.u16(static_cast<std::uint16_t>(id));
    }
    for (std::size_t i = 0; i < prop_ids.size(); ++i) {
        append_f32(out, 1.0f);
    }
}

std::vector<std::uint8_t> build_v150_bypass_and_plugin_bank() {
    auto add_obj = [](BankBuilder& hirc, std::uint8_t type, const BankBuilder& body) {
        hirc.u8(type).u32(static_cast<std::uint32_t>(body.data().size()));
        append_bytes(hirc, body.data());
    };

    // CAkFxShareSet (Gain, 8 bytes) with plugin rtpc_id == 0x30 in both StateChunk and InitialRTPC.
    BankBuilder fx;
    fx.u32(500);
    fx.u32((139u << 16) | 3u);  // Wwise Gain
    fx.u32(8);
    append_f32(fx, 0.0f);
    append_f32(fx, 0.0f);
    fx.u8(0);  // media count
    append_rtpcs_v150(fx, {0x30});
    append_states_v150(fx, {0x30});
    fx.u16(0);  // numValues

    // CAkSound with BypassFX0 (0x30), BypassFX1 (0x130), BypassFX5 (0x530) in RTPC and StateChunk,
    // and sparse effect slot 5 referencing ShareSet 500.
    BankBuilder sound;
    sound.u32(600);
    sound.u32(0x00040001);  // PCM codec source
    sound.u8(0);            // StreamType = Bank
    sound.u32(0).u32(0).u8(0);
    // NodeBaseParams (v150)
    sound.u8(0);                           // bIsOverrideParentFX
    sound.u8(1);                           // uNumFx
    sound.u8(0);                           // bitsFXBypass
    sound.u8(5).u32(500).u8(2);            // slot 5, fxID=500, bitVector=shareset(2)
    sound.u8(0);                           // bIsOverrideParentMetadata
    sound.u8(0);                           // uNumFx (metadata)
    sound.u32(0);                          // OverrideBusId
    sound.u32(0);                          // DirectParentID
    sound.u8(0);                           // byBitVector
    sound.u8(0).u8(0);                     // empty prop bundles
    sound.u8(0);                           // positioning
    sound.u8(0).u32(0);                    // aux
    sound.u8(0).u8(0).u16(0).u8(0).u8(0);  // advanced settings
    append_states_v150(sound, {0x30, 0x130, 0x530});
    append_rtpcs_v150(sound, {0x30, 0x130, 0x530});

    BankBuilder hirc;
    hirc.u32(2);
    add_obj(hirc, 0x10, fx);     // CAkFxShareSet
    add_obj(hirc, 0x02, sound);  // CAkSound

    BankBuilder bkhd;
    bkhd.u32(150).u32(7777).u32(0).u32(0).u32(0);  // version, id, language, alt, project
    bkhd.u32(0).u32(0).u32(0).u32(0).u32(0);       // dwSoundBankType + 16-byte abyBankHash (v143+)

    BankBuilder bank;
    bank.chunk("BKHD", bkhd);
    bank.chunk("HIRC", hirc);
    return bank.data();
}

}  // namespace

TEST_CASE("v146+ BypassFX slot decoding supports >4 slots and does not mislabel plugin 0x30") {
    const auto bytes = build_v150_bypass_and_plugin_bank();
    const auto root = wwiser::parse_bank(bytes, "v150.bnk", "");
    REQUIRE(root->error_count() == 0);

    const auto* fx = wwiser::find_hirc_object(*root, 500);
    REQUIRE(fx != nullptr);
    const auto effect = read_effect(*fx);
    REQUIRE(effect.rtpcs.size() == 1);
    CHECK(effect.rtpcs[0].param_id == 0x30);
    CHECK(effect.rtpcs[0].param != "BypassFX0");
    REQUIRE(effect.states.properties.size() == 1);
    CHECK(effect.states.properties[0].param_id == 0x30);
    CHECK(effect.states.properties[0].param != "BypassFX0");

    const auto* sound = wwiser::find_hirc_object(*root, 600);
    REQUIRE(sound != nullptr);
    const auto* rtpcs_node = wwiser::find_object(*sound, "InitialRTPC");
    REQUIRE(rtpcs_node != nullptr);
    const auto rtpcs = read_rtpcs(NodeView(rtpcs_node));
    REQUIRE(rtpcs.size() == 3);
    CHECK(rtpcs[0].param == "BypassFX0");
    CHECK(rtpcs[1].param == "BypassFX1");
    CHECK(rtpcs[2].param == "BypassFX5");

    const auto* state_node = wwiser::find_object(*sound, "StateChunk");
    REQUIRE(state_node != nullptr);
    const auto states = read_state_chunk(NodeView(state_node));
    REQUIRE(states.properties.size() == 3);
    CHECK(states.properties[0].param == "BypassFX0");
    CHECK(states.properties[1].param == "BypassFX1");
    CHECK(states.properties[2].param == "BypassFX5");
    REQUIRE(states.groups.size() == 1);
    REQUIRE(states.groups[0].states.size() == 1);
    REQUIRE(states.groups[0].states[0].values.size() == 3);
    CHECK(states.groups[0].states[0].values[0].param == "BypassFX0");
    CHECK(states.groups[0].states[0].values[1].param == "BypassFX1");
    CHECK(states.groups[0].states[0].values[2].param == "BypassFX5");
}

TEST_CASE("Wwise 2023.1 adapt_object_schema moves BypassEffect RTPCs/states into positional EffectSlots") {
    XmlElement sound("Sound");
    sound.attr("Name", "Test").attr("ID", "{11111111-1111-1111-1111-111111111111}");

    auto& props = sound.add("PropertyList");
    // BypassEffect0 with Value="False" and an RTPC -> must NOT emit Bypass Value="True", must move RTPC.
    auto& bypass0 = props.add("Property");
    bypass0.attr("Name", "BypassEffect0").attr("Type", "bool").attr("Value", "False");
    auto& rtpc0 = bypass0.add("RTPCList").add("RTPC");
    rtpc0.attr("Name", "").attr("ID", "{22222222-2222-2222-2222-222222222222}");
    rtpc0.add("Curve").attr("Name", "").attr("ID", "{33333333-3333-3333-3333-333333333333}");

    // Linked BypassEffect2 and RenderEffect2 stored via <ValueList><Value>True</Value></ValueList>.
    props.add("Property").attr("Name", "BypassEffect2").attr("Type", "bool").add("ValueList").add("Value").text("True");
    props.add("Property").attr("Name", "RenderEffect2").attr("Type", "bool").add("ValueList").add("Value").text("True");

    // Sparse slot 5 with BypassEffect5 RTPC only.
    auto& bypass5 = props.add("Property");
    bypass5.attr("Name", "BypassEffect5").attr("Type", "bool");
    auto& rtpc5 = bypass5.add("RTPCList").add("RTPC");
    rtpc5.attr("Name", "").attr("ID", "{44444444-4444-4444-4444-444444444444}");
    rtpc5.add("Curve").attr("Name", "").attr("ID", "{55555555-5555-5555-5555-555555555555}");

    // BypassEffect9 with Value="False" and no RTPC/state must NOT extend positional slots past 5.
    props.add("Property").attr("Name", "BypassEffect9").attr("Type", "bool").attr("Value", "False");

    // StateInfo with only BypassEffect5 state -> state moves to slot 5, StateGroupList stays on parent.
    auto& state_info = sound.add("StateInfo");
    state_info.add("StatePropertyList").add("Property").attr("Name", "BypassEffect5");
    state_info.add("StateGroupList")
        .add("StateGroupInfo")
        .add("StateGroupRef")
        .attr("Name", "Group")
        .attr("ID", "{66666666-6666-6666-6666-666666666666}");
    auto& assignment = state_info.add("CustomStateList").add("CustomState");
    assignment.add("StateRef").attr("Name", "On").attr("ID", "{77777777-7777-7777-7777-777777777777}");
    assignment.add("CustomState")
        .attr("Name", "")
        .attr("ID", "{88888888-8888-8888-8888-888888888888}")
        .add("PropertyList")
        .add("Property")
        .attr("Name", "BypassEffect5")
        .attr("Type", "bool")
        .attr("Value", "True");

    adapt_object_schema(sound, "{99999999-9999-9999-9999-999999999999}", ProjectVersion::Wwise2023_1);
    const std::string xml = xml_document(sound);

    // Exactly 6 positional EffectSlots (0..5), keeping slots 1, 3, 4 as empty placeholders.
    const auto object_lists = std::ranges::find(sound.children(), "ObjectLists", &XmlElement::name);
    REQUIRE(object_lists != sound.children().end());
    const auto effects_list = std::ranges::find_if(object_lists->children(), [](const XmlElement& c) {
        return c.name() == "ObjectList" && c.attribute("Name") == "Effects";
    });
    REQUIRE(effects_list != object_lists->children().end());
    REQUIRE(effects_list->children().size() == 6);

    auto slot_at = [&](std::size_t index) -> const XmlElement& {
        auto it = effects_list->children().begin();
        std::advance(it, index);
        return it->children().front().children().front();
    };
    const auto& slot0 = slot_at(0);
    const auto& slot1 = slot_at(1);
    const auto& slot2 = slot_at(2);
    const auto& slot3 = slot_at(3);
    const auto& slot4 = slot_at(4);
    const auto& slot5 = slot_at(5);
    CHECK_FALSE(slot1.has_children());
    CHECK_FALSE(slot3.has_children());
    CHECK_FALSE(slot4.has_children());

    // Slot 0 has Bypass RTPC moved into ObjectLists/ObjectList[Name="RTPC"], and no PropertyList (Value was False).
    CHECK(std::ranges::find(slot0.children(), "PropertyList", &XmlElement::name) == slot0.children().end());
    const auto slot0_lists = std::ranges::find(slot0.children(), "ObjectLists", &XmlElement::name);
    REQUIRE(slot0_lists != slot0.children().end());
    const auto slot0_rtpc_list = std::ranges::find_if(slot0_lists->children(), [](const XmlElement& c) {
        return c.name() == "ObjectList" && c.attribute("Name") == "RTPC";
    });
    REQUIRE(slot0_rtpc_list != slot0_lists->children().end());
    CHECK(xml_document(*slot0_rtpc_list).find("PropertyName\" Type=\"string\" Value=\"Bypass\"") != std::string::npos);

    // Slot 2 has Bypass="True" and Render="True" from ValueList.
    const auto slot2_props = std::ranges::find(slot2.children(), "PropertyList", &XmlElement::name);
    REQUIRE(slot2_props != slot2.children().end());
    CHECK(std::ranges::any_of(slot2_props->children(), [](const XmlElement& p) {
        return p.attribute("Name") == "Bypass" && p.attribute("Value") == "True";
    }));
    CHECK(std::ranges::any_of(slot2_props->children(), [](const XmlElement& p) {
        return p.attribute("Name") == "Render" && p.attribute("Value") == "True";
    }));

    // Slot 5 has StateInfo WITHOUT duplicated StateGroupList.
    const auto slot5_state_info = std::ranges::find(slot5.children(), "StateInfo", &XmlElement::name);
    REQUIRE(slot5_state_info != slot5.children().end());
    CHECK(std::ranges::find(slot5_state_info->children(), "StateGroupList", &XmlElement::name) ==
          slot5_state_info->children().end());

    CHECK(xml.find("PropertyName\" Type=\"string\" Value=\"Bypass\"") != std::string::npos);
    CHECK(xml.find("BypassEffect0") == std::string::npos);
    CHECK(xml.find("BypassEffect2") == std::string::npos);
    CHECK(xml.find("BypassEffect5") == std::string::npos);
    CHECK(xml.find("BypassEffect9") == std::string::npos);
    CHECK(xml.find("RenderEffect2") == std::string::npos);
    CHECK(xml.find("<Property Name=\"Bypass\" Type=\"bool\" Value=\"True\"/>") != std::string::npos);

    // Parent keeps StateInfo with StateGroupList, and no dangling CustomStateList or StatePropertyList.
    const auto parent_state_info = std::ranges::find(sound.children(), "StateInfo", &XmlElement::name);
    REQUIRE(parent_state_info != sound.children().end());
    CHECK(std::ranges::find(parent_state_info->children(), "StateGroupList", &XmlElement::name) !=
          parent_state_info->children().end());
    CHECK(std::ranges::find(parent_state_info->children(), "CustomStateList", &XmlElement::name) ==
          parent_state_info->children().end());
    CHECK(std::ranges::find(parent_state_info->children(), "StatePropertyList", &XmlElement::name) ==
          parent_state_info->children().end());

    // Empty Playlist and TransitionList do not crash.
    XmlElement mpc("MusicPlaylistContainer");
    mpc.attr("Name", "MPC").attr("ID", "{AAAAAAAA-AAAA-AAAA-AAAA-AAAAAAAAAAAA}");
    mpc.add("Playlist");
    mpc.add("TransitionList");
    CHECK_NOTHROW(adapt_object_schema(mpc, "{99999999-9999-9999-9999-999999999999}", ProjectVersion::Wwise2023_1));
}

TEST_CASE("Wwise 2023.1 export converts music objects and EffectSlots end-to-end") {
    const fs::path fixture_dir = fs::path(WQ_TEST_FIXTURES_DIR);
    TempDir dir("wq_project_2023_export");
    const fs::path out_dir = dir.path / "Proj2023";

    const auto init_file = fixture_dir / "wwise2019" / "game" / "Init.bnk";
    const auto music_file = fixture_dir / "wwise2019" / "game" / "MusicBank.bnk";
    const auto test_file = fixture_dir / "wwise2019" / "game" / "TestBank.bnk";
    if (!fs::is_regular_file(init_file) || !fs::is_regular_file(music_file) || !fs::is_regular_file(test_file)) {
        SKIP("wwise2019 fixture banks missing");
    }

    Workspace ws;
    const InputFile inputs[] = {
        {init_file, init_file.parent_path(), FileKind::Bank, true},
        {music_file, music_file.parent_path(), FileKind::Bank, true},
        {test_file, test_file.parent_path(), FileKind::Bank, true},
    };
    ws.add(load_inputs(inputs, {}, {}));

    ProjectExportOptions options;
    options.folder = out_dir;
    options.version = ProjectVersion::Wwise2023_1;
    options.write_audio = false;
    const auto report = export_project(ws, options);
    CHECK(fs::is_regular_file(report.project_file));
    CHECK(report.music > 0);
    CHECK(report.soundbanks > 0);

    bool found_transition_root = false;
    bool found_music_list = false;
    for (const auto& entry : fs::recursive_directory_iterator(out_dir)) {
        if (entry.path().extension() != ".wwu") {
            continue;
        }
        const std::string xml = read_text(entry.path());
        if (xml.find("Name=\"TransitionRoot\"") != std::string::npos) {
            found_transition_root = true;
        }
        if (xml.find("Name=\"Cues\"") != std::string::npos || xml.find("Name=\"Clips\"") != std::string::npos ||
            xml.find("Name=\"Sequences\"") != std::string::npos) {
            found_music_list = true;
        }
    }
    CHECK(found_transition_root);
    CHECK(found_music_list);
}

TEST_CASE("Wwise 2023.1 export recovers Convolution Reverb IR and writes SoundEngineBlockSize") {
    auto put = [](std::vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value, unsigned width) {
        for (unsigned i = 0; i < width; ++i) {
            bytes[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
        }
    };
    // Minimal type-0 (overlap-save, full precision) IR with block_size=256, 48 kHz, 1ch, 2 zeroed partitions.
    constexpr unsigned kBlock = 256;
    constexpr unsigned kFft = 2 * kBlock;
    constexpr std::size_t kPartitions = 2;
    const std::size_t payload_offset = ((48 + 2 * kPartitions + 15) / 16) * 16;
    std::vector<std::uint8_t> ir(payload_offset, 0);
    put(ir, 0, kBlock, 2);
    put(ir, 2, 0, 2);  // media type 0 (full precision float32)
    put(ir, 4, kFft, 4);
    put(ir, 8, 48000, 4);
    put(ir, 12, 0x4101, 4);  // 1ch standard mono (mask 0x4)
    put(ir, 16, kPartitions, 4);
    put(ir, 28, static_cast<std::uint32_t>(kPartitions), 4);
    put(ir, 32, 2, 4);
    put(ir, 36, 2, 2);

    BankBuilder didx;
    didx.u32(777).u32(0).u32(static_cast<std::uint32_t>(ir.size()));
    BankBuilder data;
    append_bytes(data, ir);

    BankBuilder fx;
    fx.u32(555);
    fx.u32(static_cast<std::uint32_t>(kConvolutionReverb));
    fx.u32(57);  // 56-byte params + 1-byte v150 trailer {2}
    for (int i = 0; i < 14; ++i) {
        fx.u32(0);
    }
    fx.u8(2);           // v150 trailer
    fx.u8(1);           // 1 media entry
    fx.u8(0);           // media index 0
    fx.u32(777);        // sourceId
    fx.u16(0);          // InitialRTPC count
    append_var(fx, 0);  // StateChunk stateProps
    append_var(fx, 0);  // StateChunk pStateChunks
    fx.u16(0);          // numValues

    BankBuilder hirc;
    hirc.u32(1);
    hirc.u8(0x10).u32(static_cast<std::uint32_t>(fx.data().size()));
    append_bytes(hirc, fx.data());

    BankBuilder bkhd;
    bkhd.u32(150).u32(8888).u32(0).u32(0).u32(0);

    BankBuilder bank;
    bank.chunk("BKHD", bkhd);
    bank.chunk("DIDX", didx);
    bank.chunk("DATA", data);
    bank.chunk("HIRC", hirc);

    TempDir dir("wq_project_2023_conv");
    const auto bank_file = dir.path / "Conv.bnk";
    const auto out_dir = dir.path / "Proj2023";
    write_raw(bank_file, bank.data());

    Workspace ws;
    const InputFile inputs[] = {{bank_file, dir.path, FileKind::Bank, true}};
    ws.add(load_inputs(inputs, {}, {}));

    ProjectExportOptions options;
    options.folder = out_dir;
    options.version = ProjectVersion::Wwise2023_1;
    options.write_audio = true;
    const auto report = export_project(ws, options);
    CHECK(report.effects == 1);

    const fs::path ir_dir = out_dir / "Originals" / "Plugins" / "Wwise Convolution Reverb" / "Wave Quench";
    REQUIRE(fs::is_directory(ir_dir));
    std::size_t wav_count = 0;
    for (const auto& entry : fs::directory_iterator(ir_dir)) {
        if (entry.path().extension() == ".wav") {
            ++wav_count;
        }
    }
    CHECK(wav_count == 1);

    const auto effects_wwu = out_dir / "Effects" / "Default Work Unit.wwu";
    REQUIRE(fs::is_regular_file(effects_wwu));
    const std::string xml = read_text(effects_wwu);
    CHECK(xml.find("Name=\"SoundEngineBlockSize\" Type=\"int32\" Value=\"256\"") != std::string::npos);
    CHECK(xml.find("Name=\"FullPrecisionMedia\" Type=\"bool\" Value=\"True\"") != std::string::npos);
}

namespace {

// Minimal v150 bank with one sound referencing a StateGroup (only *_on state)
// and one SwitchContainer referencing two SwitchGroups (only one switch each).
std::vector<std::uint8_t> bank_with_sync_groups(std::uint32_t state_group, std::uint32_t state_on,
                                                std::uint32_t switch_group_a, std::uint32_t switch_a1,
                                                std::uint32_t switch_group_b, std::uint32_t switch_b1) {
    auto write_node_base = [&](BankBuilder& out, std::uint32_t parent, bool with_state) {
        out.u8(0).u8(0).u8(0).u8(0).u32(0).u32(parent).u8(0);  // fx(2), metadata(2), override, parent, priority
        out.u8(0).u8(0);                                        // empty property bundles
        out.u8(0);                                              // positioning
        out.u8(0).u32(0);                                       // aux
        out.u8(0).u8(0).u16(0).u8(0).u8(0);                     // advanced
        if (with_state) {
            append_states_v150(out, {0}, state_group, state_on);
        } else {
            append_var(out, 0);
            append_var(out, 0);
        }
        out.u16(0);  // InitialRTPC
    };

    BankBuilder snd;
    snd.u32(101).u32(0x00040001).u8(0).u32(201).u32(0).u8(0);  // SFX sound
    write_node_base(snd, 0, true);

    auto make_sw = [&](std::uint32_t id, std::uint32_t group_id, std::uint32_t value_id) {
        BankBuilder sw;
        sw.u32(id);
        write_node_base(sw, 0, false);
        sw.u8(0).u32(group_id).u32(value_id).u8(0);  // eGroupType=Switch
        sw.u32(0);                                   // children
        sw.u32(1).u32(value_id).u32(0);              // SwitchList: 1 item, 0 nodes
        sw.u32(0);                                   // switch params
        return sw;
    };
    const auto sw_a = make_sw(102, switch_group_a, switch_a1);
    const auto sw_b = make_sw(103, switch_group_b, switch_b1);

    BankBuilder hirc;
    hirc.u32(3);
    hirc.u8(0x02).u32(static_cast<std::uint32_t>(snd.data().size()));
    append_bytes(hirc, snd.data());
    hirc.u8(0x06).u32(static_cast<std::uint32_t>(sw_a.data().size()));
    append_bytes(hirc, sw_a.data());
    hirc.u8(0x06).u32(static_cast<std::uint32_t>(sw_b.data().size()));
    append_bytes(hirc, sw_b.data());

    BankBuilder bkhd;
    bkhd.u32(150).u32(9999).u32(0).u32(0).u32(0);
    bkhd.u32(0).u32(0).u32(0).u32(0).u32(0);  // dwSoundBankType + 16-byte abyBankHash (v143+)

    BankBuilder bank;
    bank.chunk("BKHD", bkhd);
    bank.chunk("HIRC", hirc);
    return bank.data();
}

}  // namespace

TEST_CASE("project export recovers missing states and switches from companion files and .wqn") {
    const auto sg = wwiser::fnv::hash("SG_Flag");
    const auto st_off = wwiser::fnv::hash("SG_Flag_off");
    const auto st_on = wwiser::fnv::hash("SG_Flag_on");
    const auto sw_a = wwiser::fnv::hash("SW_One");
    const auto sw_b = wwiser::fnv::hash("SW_Two");
    const auto sw_on = wwiser::fnv::hash("Shared_On");
    const auto bank_bytes = bank_with_sync_groups(sg, st_on, sw_a, sw_on, sw_b, sw_on);

    auto run_case = [&](const char* case_name, auto&& setup_companion) {
        TempDir dir(case_name);
        const auto bank_file = dir.path / "Sync.bnk";
        const auto out_dir = dir.path / "Project";
        write_raw(bank_file, bank_bytes);
        NameSources sources;
        setup_companion(dir.path, sources);

        Workspace ws;
        const InputFile inputs[] = {{bank_file, dir.path, FileKind::Bank, true}};
        ws.add(load_inputs(inputs, {}, {}));
        REQUIRE(ws.roots().size() == 1);
        REQUIRE(ws.roots()[0]->error_count() == 0);
        auto names = load_names(ws.roots(), sources, {});
        ws.set_names(names.names);

        ProjectExportOptions options;
        options.folder = out_dir;
        options.version = ProjectVersion::Wwise2023_1;
        options.write_audio = false;
        (void)export_project(ws, options);

        const std::string states_xml = read_text(out_dir / "States" / "Default Work Unit.wwu");
        const std::string switches_xml = read_text(out_dir / "Switches" / "Default Work Unit.wwu");
        return std::pair{states_xml, switches_xml};
    };

    // 1. SoundbanksInfo.xml (with an unrelated StateGroup that must NOT be added).
    {
        const auto [states_xml, switches_xml] = run_case("wq_export_sync_xml", [&](const fs::path& dir, NameSources&) {
            const std::string xml = std::format(R"(
<SoundBanksInfo>
  <SoundBanks>
    <SoundBank Id="1">
      <StateGroups>
        <StateGroup Id="{}" Name="SG_Flag">
          <States>
            <State Id="{}" Name="None"/>
            <State Id="{}" Name="SG_Flag_off"/>
            <State Id="{}" Name="SG_Flag_on"/>
          </States>
        </StateGroup>
        <StateGroup Id="{}" Name="SG_Unrelated">
          <States>
            <State Id="{}" Name="SG_Unrelated_val"/>
          </States>
        </StateGroup>
      </StateGroups>
      <SwitchGroups>
        <SwitchGroup Id="{}" Name="SW_One">
          <Switches>
            <Switch Id="{}" Name="Shared_On"/>
            <Switch Id="{}" Name="Shared_Off"/>
          </Switches>
        </SwitchGroup>
      </SwitchGroups>
    </SoundBank>
  </SoundBanks>
</SoundBanksInfo>
)",
                sg, wwiser::fnv::hash("None"), st_off, st_on, wwiser::fnv::hash("SG_Unrelated"),
                wwiser::fnv::hash("SG_Unrelated_val"), sw_a, sw_on, wwiser::fnv::hash("Shared_Off"));
            write_raw(dir / "SoundbanksInfo.xml", {xml.begin(), xml.end()});
        });
        CHECK(states_xml.find("Name=\"SG_Flag\"") != std::string::npos);
        CHECK(states_xml.find("Name=\"None\"") != std::string::npos);
        CHECK(states_xml.find("Name=\"SG_Flag_on\"") != std::string::npos);
        CHECK(states_xml.find("Name=\"SG_Flag_off\"") != std::string::npos);
        CHECK(states_xml.find("SG_Unrelated") == std::string::npos);
        CHECK(switches_xml.find("Name=\"Shared_On\"") != std::string::npos);
        CHECK(switches_xml.find("Name=\"Shared_Off\"") != std::string::npos);
    }

    // 2. SoundbanksInfo.json
    {
        const auto [states_xml, switches_xml] = run_case("wq_export_sync_json", [&](const fs::path& dir, NameSources&) {
            const std::string json = R"({
  "SoundBanksInfo": {
    "SoundBanks": [{
      "StateGroups": [{
        "Name": "SG_Flag",
        "States": [
          {"Name": "None"},
          {"Name": "SG_Flag_off"},
          {"Name": "SG_Flag_on"}
        ]
      }],
      "SwitchGroups": [{
        "Name": "SW_One",
        "Switches": [
          {"Name": "Shared_On"},
          {"Name": "Shared_Off"}
        ]
      }]
    }]
  }
})";
            write_raw(dir / "SoundbanksInfo.json", {json.begin(), json.end()});
        });
        CHECK(states_xml.find("Name=\"SG_Flag_off\"") != std::string::npos);
        CHECK(switches_xml.find("Name=\"Shared_Off\"") != std::string::npos);
    }

    // 3. Wwise_IDs.h
    {
        const auto [states_xml, switches_xml] = run_case("wq_export_sync_hdr", [&](const fs::path& dir, NameSources&) {
            const std::string hdr = std::format(R"(
namespace AK
{{
    namespace STATES
    {{
        namespace SG_Flag
        {{
            static const AkUniqueID GROUP = {}U;
            namespace STATE
            {{
                static const AkUniqueID NONE = {}U;
                static const AkUniqueID SG_FLAG_OFF = {}U;
                static const AkUniqueID SG_FLAG_ON = {}U;
            }}
        }}
    }}
}}
)",
                sg, wwiser::fnv::hash("NONE"), st_off, st_on);
            write_raw(dir / "Wwise_IDs.h", {hdr.begin(), hdr.end()});
        });
        CHECK(states_xml.find("Name=\"SG_FLAG_OFF\"") != std::string::npos);
        CHECK(states_xml.find("Name=\"SG_FLAG_ON\"") != std::string::npos);
        (void)switches_xml;
    }

    // 4. .wqn name base with shared values across SW_One and SW_Two, plus [Ungrouped].
    {
        const auto [states_xml, switches_xml] = run_case("wq_export_sync_wqn", [&](const fs::path& dir, NameSources& s) {
            const std::string wqn =
                "@version 1\n"
                "[States]\n"
                "SG_Flag\n"
                "  SG_Flag_off\n"
                "  SG_Flag_on\n"
                "[Switches]\n"
                "SW_One\n"
                "  Shared_On\n"
                "  Shared_Off\n"
                "SW_Two\n"
                "  Shared_On\n"
                "  Shared_Off\n"
                "[Ungrouped]\n"
                "SG_Flag_orphan\n";
            const auto wqn_file = dir / "test.wqn";
            write_raw(wqn_file, {wqn.begin(), wqn.end()});
            s.bases.push_back(wqn_file);
        });
        CHECK(states_xml.find("Name=\"SG_Flag_off\"") != std::string::npos);
        CHECK(states_xml.find("Name=\"SG_Flag_on\"") != std::string::npos);
        CHECK(states_xml.find("SG_Flag_orphan") == std::string::npos);
        // Both SW_One and SW_Two must receive Shared_Off.
        const auto first_off = switches_xml.find("Name=\"Shared_Off\"");
        REQUIRE(first_off != std::string::npos);
        CHECK(switches_xml.find("Name=\"Shared_Off\"", first_off + 1) != std::string::npos);
    }
}

TEST_CASE("project export configures post-generation xorpad encryption", "[project][xorpad]") {
    const std::vector<std::uint8_t> key{
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x97, 0xB2, 0xF5, 0xD2,
        0x7E, 0xA8, 0x7D, 0xC5, 0x03, 0x05, 0x0C, 0xD1, 0xD4, 0x03, 0x04, 0x6B,
    };

    const auto make_bank_dir = [](const TempDir& temp) {
        BankBuilder bkhd;
        bkhd.u32(150);
        bkhd.u32(12345);
        bkhd.u32(0);
        bkhd.u16(16);
        bkhd.u16(0);
        bkhd.u32(1);
        BankBuilder hirc;
        hirc.u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd);
        bank.chunk("HIRC", hirc);
        const auto file = temp.path / "bank" / "Plain.bnk";
        write_raw(file, bank.data());
        return file;
    };

    const auto load_ws = [](const fs::path& file, std::optional<std::vector<std::uint8_t>> xorpad, bool recovered) {
        Workspace ws;
        if (xorpad) {
            ws.set_xorpad(std::move(*xorpad), recovered);
        }
        const InputFile inputs[] = {{file, file.parent_path(), FileKind::Bank, true}};
        auto batch = load_inputs(inputs, {}, ws.bank_options());
        REQUIRE(batch.failures.empty());
        ws.add(std::move(batch));
        return ws;
    };

    // 1. Wwise 2019.2 and 2023.1 with loaded xorpad.
    for (const ProjectVersion version : {ProjectVersion::Wwise2019_2, ProjectVersion::Wwise2023_1}) {
        TempDir temp(version == ProjectVersion::Wwise2019_2 ? "wq_export_xorpad_2019" : "wq_export_xorpad_2023");
        const auto bank_file = make_bank_dir(temp);
        auto ws = load_ws(bank_file, key, false);

        ProjectExportOptions opts;
        opts.folder = temp.path / "out";
        opts.version = version;
        opts.write_audio = false;
        const auto report = export_project(ws, opts);

        const auto tools = opts.folder / "Tools";
        REQUIRE(fs::is_regular_file(tools / "xorpad.bin"));
        REQUIRE(fs::is_regular_file(tools / "encrypt_banks.ps1"));
        CHECK(read_bytes(tools / "xorpad.bin") == key);
        const std::string script = read_text(tools / "encrypt_banks.ps1");
        CHECK(script.find("-bxor") != std::string::npos);
        CHECK(script.find("0x42") != std::string::npos);

        const std::string wproj = read_text(report.project_file);
        CHECK(wproj.find("Encrypt SoundBank Headers") != std::string::npos);
        CHECK(wproj.find("Tools\\encrypt_banks.ps1") != std::string::npos);
        if (version == ProjectVersion::Wwise2019_2) {
            CHECK(wproj.find("CopyStreamedFilesExePath") != std::string::npos);
        }
    }

    // 2. Disabled with encrypt_banks = false.
    {
        TempDir temp("wq_export_xorpad_off");
        const auto bank_file = make_bank_dir(temp);
        auto ws = load_ws(bank_file, key, false);

        ProjectExportOptions opts;
        opts.folder = temp.path / "out";
        opts.write_audio = false;
        opts.encrypt_banks = false;
        const auto report = export_project(ws, opts);

        CHECK_FALSE(fs::exists(opts.folder / "Tools"));
        CHECK(read_text(report.project_file).find("encrypt_banks.ps1") == std::string::npos);
    }

    // 3. Unencrypted workspace without xorpad.
    {
        TempDir temp("wq_export_xorpad_none");
        const auto bank_file = make_bank_dir(temp);
        auto ws = load_ws(bank_file, std::nullopt, false);

        ProjectExportOptions opts;
        opts.folder = temp.path / "out";
        opts.write_audio = false;
        const auto report = export_project(ws, opts);

        CHECK_FALSE(fs::exists(opts.folder / "Tools"));
        CHECK(read_text(report.project_file).find("encrypt_banks.ps1") == std::string::npos);
    }

    // 4. Recovered xorpad emits a warning note.
    {
        TempDir temp("wq_export_xorpad_recovered");
        const auto bank_file = make_bank_dir(temp);
        auto ws = load_ws(bank_file, key, true);

        ProjectExportOptions opts;
        opts.folder = temp.path / "out";
        opts.write_audio = false;
        opts.language = i18n::Language::English;
        const auto report = export_project(ws, opts);

        CHECK(fs::is_regular_file(opts.folder / "Tools" / "xorpad.bin"));
        const bool has_warning = std::ranges::any_of(report.notes, [](const std::string& note) {
            return note.find("recovered xorpad.bin") != std::string::npos;
        });
        CHECK(has_warning);
    }
}

TEST_CASE("MediaReader matches Workspace::media_bytes across disk, edited, loose, and concurrent reads",
          "[project][media_reader]") {
    const fs::path fixture_dir = fs::path(WQ_TEST_FIXTURES_DIR);
    const auto bank_file = fixture_dir / "wwise2019" / "game" / "TestBank.bnk";
    const auto pck_file = fixture_dir / "wwise2019" / "pck" / "TestBank.pck";
    if (!fs::is_regular_file(bank_file) || !fs::is_regular_file(pck_file)) {
        SKIP("wwise2019 fixture bank/pck missing");
    }

    TempDir temp("wq_media_reader_parity");
    const auto loose_file = temp.path / "99990001.wem";
    const std::vector<std::uint8_t> loose_bytes{1, 2, 3, 4, 5, 6, 7, 8};
    write_raw(loose_file, loose_bytes);

    Workspace ws;
    const InputFile inputs[] = {
        {bank_file, bank_file.parent_path(), FileKind::Bank, true},
        {pck_file, pck_file.parent_path(), FileKind::Package, true},
        {loose_file, temp.path, FileKind::Media, true},
    };
    ws.add(load_inputs(inputs, {}, {}));

    std::vector<MediaLocation> all_locations;
    for (std::size_t i = 0; i < ws.banks().size(); ++i) {
        const auto media = ws.file_media({FileKind::Bank, i});
        all_locations.insert(all_locations.end(), media.begin(), media.end());
    }
    for (std::size_t i = 0; i < ws.packages().size(); ++i) {
        const auto media = ws.file_media({FileKind::Package, i});
        all_locations.insert(all_locations.end(), media.begin(), media.end());
    }
    for (std::size_t i = 0; i < ws.media_files().size(); ++i) {
        const auto media = ws.file_media({FileKind::Media, i});
        all_locations.insert(all_locations.end(), media.begin(), media.end());
    }
    REQUIRE(all_locations.size() >= 2);

    std::vector<std::vector<std::uint8_t>> expected;
    expected.reserve(all_locations.size());
    for (const auto& loc : all_locations) {
        expected.push_back(ws.media_bytes(loc));
    }

    // Concurrent reads on unedited disk bank, unedited disk pck, and loose .wem.
    {
        MediaReader reader(ws);
        std::vector<bool> ok(all_locations.size(), false);
        parallel_for(all_locations.size() * 4, [&](std::size_t idx) {
            thread_local MediaReader::StreamCache cache;
            const std::size_t i = idx % all_locations.size();
            const auto actual = reader.read(all_locations[i], cache);
            if (actual == expected[i]) {
                ok[i] = true;
            }
        });
        for (std::size_t i = 0; i < ok.size(); ++i) {
            CHECK(ok[i]);
        }
    }

    // Edit one bank entry and one package entry (if available) and verify MediaReader sees new bytes.
    const auto bank_media = ws.file_media({FileKind::Bank, 0});
    if (!bank_media.empty()) {
        std::vector<std::uint8_t> replacement(bank_media.front().size, 0xAB);
        ws.replace_media(bank_media.front().id, replacement, temp.path / "rep_bank.wem");
    }
    const auto pck_media = ws.file_media({FileKind::Package, 0});
    if (!pck_media.empty()) {
        const auto& target = pck_media.front();
        if (bank_media.empty() || target.id != bank_media.front().id) {
            std::vector<std::uint8_t> replacement(target.size, 0xCD);
            ws.replace_media(target.id, replacement, temp.path / "rep_pck.wem");
        }
    }

    MediaReader edited_reader(ws);
    MediaReader::StreamCache cache;
    for (const auto& loc : all_locations) {
        CHECK(edited_reader.read(loc, cache) == ws.media_bytes(loc));
    }
}

TEST_CASE("Wwise export uses media stems and preserves named sounds", "[project][export]") {
    TempDir temp("wq_media_names");
    const auto bank = temp.path / "TestBank.bnk";
    fs::copy_file(fs::path(WQ_TEST_FIXTURES_DIR) / "wwise2019/game/TestBank.bnk", bank);
    const auto base = temp.path / "media.wqn";
    std::ofstream(base) << "@version 2\n[Media]\n30001 folder/Test shot.wav\n";
    Workspace ws;
    const InputFile inputs[] = {{bank, temp.path, FileKind::Bank, true}};
    ws.add(load_inputs(inputs, {}, {}));
    CHECK(ws.media_ids().contains(30001));
    NameSources sources;
    sources.bases.push_back(base);
    auto names = load_names(ws.roots(), sources, {});
    ws.set_names(names.names);
    ProjectExportOptions options;
    options.use_source_paths = true;
    options.folder = temp.path / "Project";
    options.write_audio = true;
    (void)export_project(ws, options);
    const auto unit = "Actor-Mixer Hierarchy/TestBank.wwu";
    const auto xml = read_text(options.folder / unit);
    CHECK(xml.find(R"(<Sound Name="Test shot")") != std::string::npos);
    CHECK(xml.find(R"(<AudioFileSource Name="Test shot")") != std::string::npos);
    CHECK(xml.find(R"(<ActiveSource Name="Test shot")") != std::string::npos);
    CHECK(fs::is_regular_file(options.folder / "Originals/SFX/folder/Test shot.wav"));
    names.names->add(10002, "KnownSound");
    options.folder = temp.path / "Named";
    (void)export_project(ws, options);
    CHECK(read_text(options.folder / unit).find(R"(<Sound Name="KnownSound")") != std::string::npos);
}

TEST_CASE("Parallel standalone and shared Originals project export writes and reuses WAVs cleanly",
          "[project][export][parallel]") {
    const fs::path fixture_dir = fs::path(WQ_TEST_FIXTURES_DIR);
    const auto bank_file = fixture_dir / "wwise2019" / "game" / "TestBank.bnk";
    const auto pck_file = fixture_dir / "wwise2019" / "pck" / "TestBank.pck";
    if (!fs::is_regular_file(bank_file) || !fs::is_regular_file(pck_file)) {
        SKIP("wwise2019 fixture bank/pck missing");
    }

    Workspace ws;
    const InputFile inputs[] = {
        {bank_file, bank_file.parent_path(), FileKind::Bank, true},
        {pck_file, pck_file.parent_path(), FileKind::Package, true},
    };
    ws.add(load_inputs(inputs, {}, {}));

    TempDir temp("wq_parallel_project_export");

    // 1. Standalone export with audio and monotonic progress check.
    {
        const fs::path out_dir = temp.path / "standalone";
        ProjectExportOptions opts;
        opts.folder = out_dir;
        opts.write_audio = true;
        opts.language = i18n::Language::English;

        std::size_t last_done = 0;
        std::size_t last_total = 0;
        bool saw_audio_stage = false;
        const auto report = export_project(ws, opts, [&](std::string_view stage, std::size_t done, std::size_t total) {
            if (stage == "Audio") {
                if (saw_audio_stage) {
                    CHECK(done >= last_done);
                    CHECK(total == last_total);
                }
                saw_audio_stage = true;
                last_done = done;
                last_total = total;
            }
        });
        CHECK(fs::is_regular_file(report.project_file));
        REQUIRE(report.audio_files > 0);
        CHECK(saw_audio_stage);
        CHECK(last_done == last_total);
        CHECK(last_total == report.audio_files);

        std::size_t wav_count = 0;
        for (const auto& entry : fs::recursive_directory_iterator(out_dir / "Originals")) {
            if (entry.is_regular_file()) {
                const auto name = entry.path().filename().string();
                CHECK_FALSE(name.starts_with(".wq-"));
                CHECK_FALSE(name.ends_with(".part"));
                if (entry.path().extension() == ".wav") {
                    ++wav_count;
                    CHECK(fs::file_size(entry.path()) >= 44);
                }
            }
        }
        CHECK(wav_count == report.audio_files);
    }

    // 2. Shared Originals extract + reuse without re-decoding or overwriting existing WAVs.
    {
        const fs::path originals_dir = temp.path / "shared_originals";
        fs::create_directories(originals_dir);

        const auto extracted = extract_originals(ws, originals_dir, i18n::Language::English);
        REQUIRE(extracted.audio_files > 0);
        CHECK(extracted.reused_audio_files == 0);

        // Modify an existing WAV on disk and verify reuse preserves it and leaves no temp files.
        std::vector<fs::path> wavs;
        for (const auto& entry : fs::recursive_directory_iterator(originals_dir)) {
            if (entry.is_regular_file()) {
                const auto name = entry.path().filename().string();
                CHECK_FALSE(name.starts_with(".wq-"));
                CHECK_FALSE(name.ends_with(".tmp"));
                CHECK_FALSE(name.ends_with(".part"));
                if (entry.path().extension() == ".wav") {
                    wavs.push_back(entry.path());
                }
            }
        }
        REQUIRE(wavs.size() == extracted.audio_files);
        const std::vector<std::uint8_t> sentinel{'R', 'I', 'F', 'F', 1, 2, 3, 4};
        write_raw(wavs.front(), sentinel);

        const fs::path addon_dir = temp.path / "addon";
        ProjectExportOptions opts;
        opts.folder = addon_dir;
        opts.originals = originals_dir;
        opts.write_audio = true;
        opts.language = i18n::Language::English;
        const auto reused = export_project(ws, opts);
        CHECK(fs::is_regular_file(reused.project_file));
        CHECK(reused.audio_files == 0);
        CHECK(reused.reused_audio_files == extracted.audio_files);
        CHECK(read_bytes(wavs.front()) == sentinel);
        const bool has_audio_note = std::ranges::any_of(reused.notes, [](const std::string& note) {
            return note.find("differs from the decoded") != std::string::npos ||
                   note.find("missing") != std::string::npos ||
                   note.find("could not be decoded") != std::string::npos;
        });
        CHECK_FALSE(has_audio_note);

        // write_audio = false also reuses all existing files.
        const fs::path no_audio_dir = temp.path / "addon_no_audio";
        opts.folder = no_audio_dir;
        opts.write_audio = false;
        const auto reused_no_audio = export_project(ws, opts);
        CHECK(reused_no_audio.audio_files == 0);
        CHECK(reused_no_audio.reused_audio_files == extracted.audio_files);
    }
}

TEST_CASE("Music clip curve points keep at least 1 ms gap in both double and float precision",
          "[project][music][curves]") {
    auto append_d64 = [](BankBuilder& out, double value) {
        const auto bits = std::bit_cast<std::uint64_t>(value);
        out.u32(static_cast<std::uint32_t>(bits & 0xFFFFFFFFULL));
        out.u32(static_cast<std::uint32_t>(bits >> 32));
    };

    // CAkMusicTrack (v150) with one clip ending at 10294.125 ms (10.294125 s),
    // matching the rounding edge case from WoT music_interactive.bnk (901355713).
    BankBuilder track;
    track.u32(791768726);  // ulID
    track.u8(0);           // uFlags
    track.u32(1);          // numSources
    // AkBankSourceData (v150)
    track.u32(0x00040001);  // ulPluginID (Vorbis)
    track.u8(0);            // StreamType = Bank
    track.u32(901355713);   // sourceID
    track.u32(0);           // uInMemoryMediaSize
    track.u8(0);            // uSourceBits
    // pPlaylist (v150)
    track.u32(1);          // numPlaylistItem
    track.u32(0);          // trackID
    track.u32(901355713);  // sourceID
    track.u32(0);          // eventID
    append_d64(track, 0.0);       // fPlayAt
    append_d64(track, 0.0);       // fBeginTrimOffset
    append_d64(track, -9.875);    // fEndTrimOffset (10304.0 - 9.875 = 10294.125)
    append_d64(track, 10304.0);   // fSrcDuration
    track.u32(1);                 // numSubTrack
    // AkClipAutomation (Volume = 0) with points crowding the end boundary.
    track.u32(1);  // numClipAutomationItem
    track.u32(0);  // uClipIndex
    track.u32(0);  // eAutoType = Volume
    track.u32(2);  // uNumPoints
    append_f32(track, 0.0f);
    append_f32(track, -0.5f);
    track.u32(4);  // Linear
    append_f32(track, 10.294f);
    append_f32(track, 0.0f);
    track.u32(4);  // Linear
    // NodeBaseParams (v150)
    track.u8(0).u8(0).u8(0).u8(0);           // fx(2), metadata(2)
    track.u32(0).u32(0).u8(0);               // override bus, parent, byBitVector
    track.u8(0).u8(0);                       // empty prop bundles
    track.u8(0);                             // positioning
    track.u8(0).u32(0);                      // aux
    track.u8(0).u8(0).u16(0).u8(0).u8(0);    // advanced
    append_var(track, 0);                    // StateChunk stateProps
    append_var(track, 0);                    // StateChunk pStateChunks
    track.u16(0);                            // InitialRTPC
    track.u8(0);                             // eTrackType = Normal
    track.u32(100);                          // iLookAheadTime

    BankBuilder hirc;
    hirc.u32(1);
    hirc.u8(0x0B).u32(static_cast<std::uint32_t>(track.data().size()));
    append_bytes(hirc, track.data());

    BankBuilder bkhd;
    bkhd.u32(150).u32(12345).u32(0).u32(0).u32(0);
    bkhd.u32(0).u32(0).u32(0).u32(0).u32(0);  // dwSoundBankType + 16-byte abyBankHash

    BankBuilder bank;
    bank.chunk("BKHD", bkhd);
    bank.chunk("HIRC", hirc);

    TempDir temp("wq_music_clip_gap");
    const auto bank_file = temp.path / "MusicGap.bnk";
    const auto out_dir = temp.path / "Project";
    write_raw(bank_file, bank.data());

    Workspace ws;
    const InputFile inputs[] = {{bank_file, temp.path, FileKind::Bank, true}};
    auto batch = load_inputs(inputs, {}, {});
    REQUIRE(batch.failures.empty());
    ws.add(std::move(batch));
    REQUIRE(ws.roots().size() == 1);
    REQUIRE(ws.roots()[0]->error_count() == 0);

    ProjectExportOptions opts;
    opts.folder = out_dir;
    opts.version = ProjectVersion::Wwise2023_1;
    opts.write_audio = false;
    (void)export_project(ws, opts);

    const std::string xml = read_text(out_dir / "Interactive Music Hierarchy" / "MusicGap.wwu");
    const auto curve_pos = xml.find("PropertyName=\"Volume\"");
    REQUIRE(curve_pos != std::string::npos);
    const auto curve_end = xml.find("</PropertyCurve>", curve_pos);
    REQUIRE(curve_end != std::string::npos);
    const std::string_view curve_xml = std::string_view(xml).substr(curve_pos, curve_end - curve_pos);

    std::vector<double> xs;
    std::size_t search = 0;
    while (true) {
        const auto open = curve_xml.find("<XPos>", search);
        if (open == std::string_view::npos) {
            break;
        }
        const auto close = curve_xml.find("</XPos>", open + 6);
        REQUIRE(close != std::string_view::npos);
        xs.push_back(std::stod(std::string(curve_xml.substr(open + 6, close - (open + 6)))));
        search = close + 7;
    }
    REQUIRE(xs.size() >= 2);
    CHECK(xs.back() == 10.29413);
    for (std::size_t i = 1; i < xs.size(); ++i) {
        CHECK(xs[i] - xs[i - 1] >= 0.001);
        CHECK(static_cast<float>(xs[i]) - static_cast<float>(xs[i - 1]) >= 0.001f);
    }
}

TEST_CASE("ProjectBuilder detects loose voice WEM language instead of emitting silence") {
    const auto make_pcm_wem = [](std::uint32_t ms, std::uint8_t fill) {
        constexpr std::uint32_t kRate = 48000;
        const std::uint32_t data_size = (kRate * ms / 1000) * 2;
        BankBuilder wem;
        wem.tag("RIFF").u32(4 + 8 + 16 + 8 + data_size).tag("WAVE");
        wem.tag("fmt ").u32(16).u16(0x0001).u16(1).u32(kRate).u32(kRate * 2).u16(2).u16(16);
        wem.tag("data").u32(data_size);
        for (std::uint32_t i = 0; i < data_size; ++i) {
            wem.u8(fill);
        }
        return wem.data();
    };
    const auto make_voice_bank = [](std::uint32_t bank_id, std::uint32_t lang_hash, std::uint32_t sound_id,
                                    std::uint32_t media_id, std::uint32_t size) {
        BankBuilder sound;
        sound.u32(sound_id).u32(0x00010001).u8(2).u32(media_id).u32(size).u8(0x01);  // Streamed, bIsLanguageSpecific=1
        sound.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
        sound.u8(0).u8(0);
        sound.u8(0);
        sound.u8(0).u32(0);
        sound.u8(0).u8(0).u16(0).u8(0).u8(0);
        sound.u8(0).u8(0);
        sound.u16(0);

        BankBuilder hirc;
        hirc.u32(1).u8(0x02).u32(static_cast<std::uint32_t>(sound.data().size()));
        append_bytes(hirc, sound.data());
        BankBuilder bkhd;
        bkhd.u32(135).u32(bank_id).u32(lang_hash).u32(0).u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);
        return bank.data();
    };
    const auto wav_size = [](const fs::path& file) { return fs::file_size(file); };

    const auto ru_wem = make_pcm_wem(100, 0x11);
    const auto en_wem = make_pcm_wem(200, 0x22);
    const auto ru_hash = wwiser::fnv::hash("ru");
    const auto en_hash = wwiser::fnv::hash("en");

    SECTION("single Russian voice bank exports real 100ms audio") {
        TempDir dir("wq_voice_loose_single");
        const auto ru_dir = dir.path / "ru";
        write_raw(ru_dir / "Voices.bnk", make_voice_bank(1001, ru_hash, 4001, 5001, static_cast<std::uint32_t>(ru_wem.size())));
        write_raw(ru_dir / "5001.wem", ru_wem);

        Workspace ws;
        ws.add(load_inputs(collect_inputs(std::array{dir.path}), {}, {}));
        ProjectExportOptions opts;
        opts.folder = dir.path / "proj";
        const auto report = export_project(ws, opts);
        CHECK(report.silent_files == 0);
        const auto out_wav = opts.folder / "Originals" / "Voices" / "ru" / "Voices" / "5001.wav";
        REQUIRE(fs::is_regular_file(out_wav));
        CHECK(wav_size(out_wav) == 9644);
    }

    SECTION("two languages with the same media ID export distinct audio, and missing language stays silent") {
        TempDir dir("wq_voice_loose_two");
        const auto ru_dir = dir.path / "ru";
        const auto en_dir = dir.path / "en";
        write_raw(ru_dir / "Voices.bnk", make_voice_bank(1001, ru_hash, 4001, 5001, static_cast<std::uint32_t>(ru_wem.size())));
        write_raw(ru_dir / "5001.wem", ru_wem);
        write_raw(en_dir / "Voices.bnk", make_voice_bank(1001, en_hash, 4001, 5001, static_cast<std::uint32_t>(en_wem.size())));
        write_raw(en_dir / "5001.wem", en_wem);

        Workspace ws;
        ws.add(load_inputs(collect_inputs(std::array{dir.path}), {}, {}));
        ProjectExportOptions opts;
        opts.folder = dir.path / "proj";
        (void)export_project(ws, opts);
        const auto ru_wav = opts.folder / "Originals" / "Voices" / "ru" / "Voices" / "5001.wav";
        const auto en_wav = opts.folder / "Originals" / "Voices" / "en" / "Voices" / "5001.wav";
        REQUIRE(fs::is_regular_file(ru_wav));
        REQUIRE(fs::is_regular_file(en_wav));
        CHECK(wav_size(ru_wav) == 9644);
        CHECK(wav_size(en_wav) == 19244);

        // Remove English WEM: en must not pick up Russian audio (either omitted or silence).
        fs::remove(en_dir / "5001.wem");
        Workspace ws_missing;
        ws_missing.add(load_inputs(collect_inputs(std::array{dir.path}), {}, {}));
        ProjectExportOptions opts_missing;
        opts_missing.folder = dir.path / "proj_missing";
        (void)export_project(ws_missing, opts_missing);
        const auto ru_wav2 = opts_missing.folder / "Originals" / "Voices" / "ru" / "Voices" / "5001.wav";
        const auto en_wav2 = opts_missing.folder / "Originals" / "Voices" / "en" / "Voices" / "5001.wav";
        CHECK(wav_size(ru_wav2) == 9644);
        CHECK((!fs::exists(en_wav2) || wav_size(en_wav2) > 90000));
    }

    SECTION("shared SFX loose WEM serves as fallback for a voice source") {
        TempDir dir("wq_voice_loose_shared");
        const auto ru_dir = dir.path / "ru";
        write_raw(ru_dir / "Voices.bnk", make_voice_bank(1001, ru_hash, 4001, 5001, static_cast<std::uint32_t>(ru_wem.size())));
        write_raw(dir.path / "5001.wem", ru_wem);

        Workspace ws;
        ws.add(load_inputs(collect_inputs(std::array{dir.path}), {}, {}));
        ProjectExportOptions opts;
        opts.folder = dir.path / "proj";
        const auto report = export_project(ws, opts);
        CHECK(report.silent_files == 0);
        const auto out_wav = opts.folder / "Originals" / "Voices" / "ru" / "Voices" / "5001.wav";
        REQUIRE(fs::is_regular_file(out_wav));
        CHECK(wav_size(out_wav) == 9644);
    }
}

TEST_CASE("MediaReader and export_project fail loudly when a source PCK changes on disk") {
    const auto make_pcm_wem = [](std::uint32_t ms, std::uint8_t fill) {
        constexpr std::uint32_t kRate = 48000;
        const std::uint32_t data_size = (kRate * ms / 1000) * 2;
        BankBuilder wem;
        wem.tag("RIFF").u32(4 + 8 + 16 + 8 + data_size).tag("WAVE");
        wem.tag("fmt ").u32(16).u16(0x0001).u16(1).u32(kRate).u32(kRate * 2).u16(2).u16(16);
        wem.tag("data").u32(data_size);
        for (std::uint32_t i = 0; i < data_size; ++i) {
            wem.u8(fill);
        }
        return wem.data();
    };
    const auto make_pck = [](std::uint32_t wem_id, const std::vector<std::uint8_t>& wem) {
        BankBuilder langs;
        langs.u32(1).u32(12).u32(0).u8('s').u8('f').u8('x').u8(0);
        BankBuilder sounds;
        sounds.u32(1);
        const std::uint32_t header_size = static_cast<std::uint32_t>(5 * 4 + langs.data().size() + 4 + (4 + 20) + 4);
        const std::uint32_t data_offset = 8 + header_size;
        sounds.u32(wem_id).u32(1).u32(static_cast<std::uint32_t>(wem.size())).u32(data_offset).u32(0);
        BankBuilder empty;
        empty.u32(0);
        BankBuilder pck;
        pck.tag("AKPK").u32(header_size).u32(1);
        pck.u32(static_cast<std::uint32_t>(langs.data().size()));
        pck.u32(4).u32(static_cast<std::uint32_t>(sounds.data().size())).u32(4);
        append_bytes(pck, langs.data());
        append_bytes(pck, empty.data());
        append_bytes(pck, sounds.data());
        append_bytes(pck, empty.data());
        append_bytes(pck, wem);
        return pck.data();
    };
    const auto make_bank = [](std::uint32_t media_id, std::uint32_t size) {
        BankBuilder sound;
        sound.u32(4001).u32(0x00010001).u8(2).u32(media_id).u32(size).u8(0);
        sound.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
        sound.u8(0).u8(0);
        sound.u8(0);
        sound.u8(0).u32(0);
        sound.u8(0).u8(0).u16(0).u8(0).u8(0);
        sound.u8(0).u8(0);
        sound.u16(0);
        BankBuilder hirc;
        hirc.u32(1).u8(0x02).u32(static_cast<std::uint32_t>(sound.data().size()));
        append_bytes(hirc, sound.data());
        BankBuilder bkhd;
        bkhd.u32(135).u32(123).u32(0).u32(0).u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);
        return bank.data();
    };

    TempDir dir("wq_stale_pck_reader");
    const auto wem = make_pcm_wem(50, 0x11);
    const auto pck_path = dir.path / "Sounds.pck";
    const auto bnk_path = dir.path / "Sounds.bnk";
    auto pck_bytes = make_pck(5001, wem);
    write_raw(pck_path, pck_bytes);
    write_raw(bnk_path, make_bank(5001, static_cast<std::uint32_t>(wem.size())));

    Workspace ws;
    const InputFile inputs[] = {{bnk_path, dir.path, FileKind::Bank, true},
                                {pck_path, dir.path, FileKind::Package, true}};
    ws.add(load_inputs(inputs, {}, {}));
    const auto copies = ws.locate_media(5001);
    REQUIRE(copies.size() == 1);

    // Mutate the PCK file size on disk after opening.
    pck_bytes.push_back(0xFF);
    write_raw(pck_path, pck_bytes);

    MediaReader reader(ws);
    MediaReader::StreamCache cache;
    CHECK_THROWS_AS(reader.read(copies.front(), cache), wwiser::ReaderError);

    ProjectExportOptions opts;
    opts.folder = dir.path / "proj";
    CHECK_THROWS_AS(export_project(ws, opts), wwiser::ReaderError);
}

TEST_CASE("SoundSeed Air Wind and Woosh export parameters, curves, deflectors, and path in 2019.2 and 2023.1") {
    const auto build_bank = [](std::uint32_t version) {
        const auto make_wind_fx = [version](std::uint32_t id) {
            BankBuilder params;
            append_f32(params, 12.0f);  // Duration
            append_f32(params, 0.0f);   // DurationRandom
            params.u16(2);              // ChannelMask = 4.0 (int16)
            append_f32(params, 3.0f);   // MinDistance
            append_f32(params, 2.0f);   // AttenuationRollOff
            append_f32(params, 1.0f);   // VelocityDynamicRange
            append_f32(params, 1.0f);   // PlaybackRate
            for (int i = 0; i < 7; ++i) {
                const float dval = i == 2 ? 0.25f : i == 3 ? 0.5f : 0.0f;
                append_f32(params, i == 0 ? 600.0f : dval);
                append_f32(params, 0.0f);
                params.u8(i == 0 ? 1 : 0);
            }
            REQUIRE(params.data().size() == kSoundSeedWindPrefixSize);
            params.u16(1);              // 1 deflector
            append_f32(params, 20.0f);  // MaxDistance
            append_f32(params, 10.0f);  // distance -> 50%
            append_f32(params, 90.0f);  // angle -> PanX=50, PanY=0
            append_f32(params, 200.0f);
            append_f32(params, 0.8f);
            append_f32(params, -3.0f);
            params.u16(1);  // 1 curve: AverageVelocity (id 0)
            params.u32(0).u16(2);
            append_f32(params, 0.0f);
            append_f32(params, -400.0f);
            params.u32(4);
            append_f32(params, 12.0f);
            append_f32(params, 1200.0f);
            params.u32(4);

            BankBuilder fx;
            fx.u32(id).u32(static_cast<std::uint32_t>(kSoundSeedWind));
            fx.u32(static_cast<std::uint32_t>(params.data().size()));
            append_bytes(fx, params.data());
            fx.u8(0);  // media
            if (version >= 145) {
                append_rtpcs_v150(fx, {0}, 9001);
                append_states_v150(fx, {0}, 9100, 9101);
                fx.u16(0);  // numValues
            } else {
                // v135 RTPC on AverageVelocity (0)
                fx.u16(1);
                fx.u32(9001).u8(0).u8(2);
                append_var(fx, 0);
                fx.u32(9200).u8(0).u16(2);
                append_f32(fx, 0.0f);
                append_f32(fx, 0.0f);
                fx.u32(4);
                append_f32(fx, 1.0f);
                append_f32(fx, 100.0f);
                fx.u32(4);
                // v135 StateChunk on AverageVelocity (0)
                append_var(fx, 1);
                append_var(fx, 0);
                fx.u8(0).u8(0);
                append_var(fx, 1);
                fx.u32(9100).u8(0);
                append_var(fx, 1);
                fx.u32(9101).u32(9300);
                fx.u16(0);  // numValues
            }
            return fx;
        };

        const auto make_woosh_fx = [version](std::uint32_t id, bool with_items) {
            BankBuilder params;
            append_f32(params, with_items ? 2.0f : 0.5f);  // Duration
            append_f32(params, 0.0f);                      // DurationRandom
            params.u16(with_items ? 2 : 1);                // ChannelMask (int32 in XML)
            append_f32(params, 10.0f);                     // MinDistance
            append_f32(params, 1.0f);                      // AttenuationRollOff
            append_f32(params, 1.0f);                      // VelocityDynamicRange
            append_f32(params, 1.0f);                      // PlaybackRate
            params.u16(with_items ? 2 : 0);                // NoiseColor = Red (int16)
            append_f32(params, 0.5f);                      // SpeedPointTimeRandom
            append_f32(params, 10.0f);                     // SpeedPointSpeedRandom
            params.u8(with_items ? 0 : 1);                 // DistanceAttenuation
            params.u16(with_items ? 4 : 1);                // Oversampling (int16)
            for (int i = 0; i < 4; ++i) {
                append_f32(params, 0.0f);
                append_f32(params, 0.0f);
                params.u8(i == 0 && with_items ? 1 : 0);
            }
            REQUIRE(params.data().size() == kSoundSeedWooshPrefixSize);
            if (!with_items) {
                params.u16(static_cast<std::uint16_t>(-1)).u16(0).u16(0).u16(0);
            } else {
                params.u16(1).u16(2);  // anchor=1, 2 deflectors
                append_f32(params, 300.0f);
                append_f32(params, 3.0f);
                append_f32(params, -6.0f);
                append_f32(params, 1200.0f);
                append_f32(params, 8.0f);
                append_f32(params, 6.0f);
                params.u16(1);  // Speed curve (id 0)
                params.u32(0).u16(2);
                append_f32(params, 0.0f);
                append_f32(params, 10.0f);
                params.u32(8);  // Exp3
                append_f32(params, 2.0f);
                append_f32(params, 40.0f);
                params.u32(4);
                params.u16(6);  // 6 path points -> Duration=6000
                append_f32(params, 5.0f);
                for (int p = 0; p < 6; ++p) {
                    append_f32(params, static_cast<float>(p));
                    append_f32(params, static_cast<float>(p) * 0.1f);
                    append_f32(params, -0.25f);
                }
            }

            BankBuilder fx;
            fx.u32(id).u32(static_cast<std::uint32_t>(kSoundSeedWoosh));
            fx.u32(static_cast<std::uint32_t>(params.data().size()));
            append_bytes(fx, params.data());
            fx.u8(0).u16(0).u16(0).u16(0);
            return fx;
        };

        const auto make_sound = [version](std::uint32_t sound_id, std::uint32_t plugin_id, std::uint32_t fx_id) {
            BankBuilder sound;
            sound.u32(sound_id).u32(plugin_id).u8(0).u32(fx_id).u32(0).u8(0);
            sound.u8(0).u8(0).u8(0);  // fx params
            if (version >= 145) {
                sound.u8(0).u8(0);  // metadata params
            }
            sound.u32(0).u32(0).u8(0).u8(0).u8(0);
            sound.u8(0).u8(0).u32(0);
            sound.u8(0).u8(0).u16(0).u8(0).u8(0);
            sound.u8(0).u8(0).u16(0);
            return sound;
        };

        const auto add_obj = [](BankBuilder& hirc, std::uint8_t type, const BankBuilder& obj) {
            hirc.u8(type).u32(static_cast<std::uint32_t>(obj.data().size()));
            append_bytes(hirc, obj.data());
        };

        BankBuilder hirc;
        hirc.u32(6);
        add_obj(hirc, 0x11, make_wind_fx(101));
        add_obj(hirc, 0x11, make_woosh_fx(201, true));
        add_obj(hirc, 0x11, make_woosh_fx(202, false));
        add_obj(hirc, 0x02, make_sound(100, static_cast<std::uint32_t>(kSoundSeedWind), 101));
        add_obj(hirc, 0x02, make_sound(200, static_cast<std::uint32_t>(kSoundSeedWoosh), 201));
        add_obj(hirc, 0x02, make_sound(203, static_cast<std::uint32_t>(kSoundSeedWoosh), 202));

        BankBuilder bkhd;
        bkhd.u32(version).u32(5555).u32(0).u32(0).u32(0);
        if (version >= 143) {
            bkhd.u32(0).u32(0).u32(0).u32(0).u32(0);
        }
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);
        return bank.data();
    };

    for (const auto [bank_ver, proj_ver] : {std::pair{std::uint32_t{135}, ProjectVersion::Wwise2019_2},
                                            std::pair{std::uint32_t{150}, ProjectVersion::Wwise2023_1}}) {
        TempDir dir(bank_ver == 135 ? "wq_soundseed_2019" : "wq_soundseed_2023");
        const auto bnk = dir.path / "soundseed.bnk";
        write_raw(bnk, build_bank(bank_ver));

        Workspace ws;
        const InputFile input{bnk, dir.path, FileKind::Bank, true};
        ws.add(load_inputs(std::span(&input, 1), {}, {}));

        ProjectExportOptions opts;
        opts.folder = dir.path / "proj";
        opts.version = proj_ver;
        opts.write_audio = false;
        const auto report = export_project(ws, opts);
        // No unknown-layout or size-mismatch warnings.
        for (const auto& note : report.notes) {
            CHECK(note.find("SoundSeed") == std::string::npos);
        }

        const auto wwu = read_text(opts.folder / "Actor-Mixer Hierarchy" / "soundseed.wwu");
        // Scalar properties and exact XML types.
        CHECK(wwu.find("<Property Name=\"Duration\" Type=\"Real64\" Value=\"12\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"ChannelMask\" Type=\"int16\" Value=\"2\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"MaxDistance\" Type=\"Real32\" Value=\"20\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"Duration\" Type=\"Real64\" Value=\"2\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"ChannelMask\" Type=\"int32\" Value=\"2\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"NoiseColor\" Type=\"int16\" Value=\"2\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"Oversampling\" Type=\"int16\" Value=\"4\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"DistanceAttenuation\" Type=\"bool\" Value=\"False\"/>") != std::string::npos);
        // Curves, deflectors, and path.
        CHECK(wwu.find("<CurveList Version=\"1\">") != std::string::npos);
        CHECK(wwu.find("<CurveInfo Name=\"AverageVelocity\">") != std::string::npos);
        CHECK(wwu.find("<WooshData>") != std::string::npos);
        CHECK(wwu.find("<CurveInfo Name=\"Speed\">") != std::string::npos);
        CHECK(wwu.find("<Path Version=\"1\">") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"Duration\" Type=\"Uint32\" Value=\"6000\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"LinearTime\" Type=\"bool\" Value=\"False\"/>") != std::string::npos);
        CHECK(wwu.find("<PluginInnerObjectList>") != std::string::npos);
        CHECK(wwu.find("<List Name=\"Deflectors\">") != std::string::npos);
        CHECK(wwu.find("PluginID=\"121\"") != std::string::npos);
        CHECK(wwu.find("PluginID=\"122\"") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"Anchor\" Type=\"bool\" Value=\"True\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"PanX\" Type=\"Real64\" Value=\"50\"/>") != std::string::npos);
        CHECK(wwu.find("<Property Name=\"PanX\" Type=\"Real64\" Value=\"0\"/>") == std::string::npos);
        // Verify tag order on Wind SourcePlugin: StateInfo / ObjectLists before Language before PluginData before
        // PluginInnerObjectList.
        const auto wind_pos = wwu.find("PluginID=\"119\"");
        REQUIRE(wind_pos != std::string::npos);
        const auto lang_pos = wwu.find("<Language>SFX</Language>", wind_pos);
        const auto data_pos = wwu.find("<PluginData>", wind_pos);
        const auto inner_pos = wwu.find("<PluginInnerObjectList>", wind_pos);
        REQUIRE(lang_pos != std::string::npos);
        REQUIRE(data_pos != std::string::npos);
        REQUIRE(inner_pos != std::string::npos);
        CHECK(lang_pos < data_pos);
        CHECK(data_pos < inner_pos);
        if (proj_ver == ProjectVersion::Wwise2023_1) {
            const auto ol_pos = wwu.find("<ObjectLists>", wind_pos);
            REQUIRE(ol_pos != std::string::npos);
            CHECK(ol_pos < lang_pos);
        }
        // Empty Woosh source (ShortID 202) must not emit empty PluginData or PluginInnerObjectList.
        const auto empty_pos = wwu.find("ShortID=\"202\"");
        REQUIRE(empty_pos != std::string::npos);
        const auto empty_end = wwu.find("</SourcePlugin>", empty_pos);
        REQUIRE(empty_end != std::string::npos);
        const auto empty_xml = wwu.substr(empty_pos, empty_end - empty_pos);
        CHECK(empty_xml.find("<PluginData>") == std::string::npos);
        CHECK(empty_xml.find("<PluginInnerObjectList>") == std::string::npos);
    }
}

TEST_CASE("project export handles Wwise 2025 ContinueAcrossSwitch and strips 2025-only plugin properties and RTPCs") {
    auto write_rtpc = [](BankBuilder& out, std::uint32_t game_param_id, std::uint32_t param_id,
                         std::uint32_t curve_id) {
        out.u32(game_param_id).u8(0).u8(0);  // RTPCID, rtpcType, rtpcAccum
        append_var(out, param_id);
        out.u32(curve_id).u8(0).u16(2);  // eScaling, 2 points
        append_f32(out, 0.0f);
        append_f32(out, 0.0f);
        out.u32(4);
        append_f32(out, 100.0f);
        append_f32(out, 1.0f);
        out.u32(4);
    };

    auto make_fx_shareset = [&](std::uint32_t id, std::uint32_t fx_id, const std::vector<std::uint8_t>& params,
                                const std::vector<std::pair<std::uint32_t, std::uint32_t>>& rtpcs) {
        BankBuilder fx;
        fx.u32(id).u32(fx_id).u32(static_cast<std::uint32_t>(params.size()));
        append_bytes(fx, params);
        fx.u8(0);  // uNumBankData
        fx.u16(static_cast<std::uint16_t>(rtpcs.size()));
        std::uint32_t curve_id = 9000 + id * 10;
        for (const auto& [gp_id, param_id] : rtpcs) {
            write_rtpc(fx, gp_id, param_id, curve_id++);
        }
        append_var(fx, 0);  // StateChunk groups
        append_var(fx, 0);  // StateChunk states
        fx.u16(0);          // numValues
        return fx;
    };

    auto write_node_base = [](BankBuilder& out, std::uint32_t parent) {
        out.u8(0).u8(0).u8(0).u8(0).u32(0).u32(parent).u8(0);  // fx, metadata, override, parent, priority
        out.u8(0).u8(0);                                        // empty property bundles
        out.u8(0);                                              // positioning
        out.u8(0).u32(0);                                       // aux
        out.u8(0).u8(0).u16(0).u8(0).u8(0);                     // advanced
        append_var(out, 0);                                     // StateChunk groups
        append_var(out, 0);                                     // StateChunk states
        out.u16(0);                                             // InitialRTPC
    };

    auto write_f32_at = [](std::vector<std::uint8_t>& buf, std::size_t off, float val) {
        const auto bits = std::bit_cast<std::uint32_t>(val);
        for (std::size_t i = 0; i < 4; ++i) {
            buf[off + i] = static_cast<std::uint8_t>(bits >> (i * 8));
        }
    };

    // 31-byte Wwise 2025 Compressor with ChannelLinkPercentage=25, LFE=0, Link=1, scope=1, sidechain=0.
    std::vector<std::uint8_t> comp(31);
    write_f32_at(comp, 0, -12.0f);
    write_f32_at(comp, 4, 4.0f);
    write_f32_at(comp, 20, 25.0f);
    comp[24] = 0;
    comp[25] = 1;
    comp[26] = 1;

    // 3-band Wwise 2025 Parametric EQ (19 + 3*14 = 61 bytes).
    std::vector<std::uint8_t> eq(19 + 3 * 14);
    eq[10] = 3;
    eq[11] = 0x07;
    for (std::size_t i = 0; i < 3; ++i) {
        eq[19 + i * 14] = 6;
        eq[20 + i * 14] = 12;
    }

    const auto gp_id = wwiser::fnv::hash("GP_Test");
    const auto comp_fx = make_fx_shareset(501, (108u << 16) | 3u, comp, {{gp_id, 0}, {gp_id, 9}});
    const auto eq_fx = make_fx_shareset(502, (105u << 16) | 3u, eq, {{gp_id, 303}, {gp_id, 403}});

    const auto sw_group = wwiser::fnv::hash("SW_Test");
    const auto sw_val = wwiser::fnv::hash("SW_On");
    BankBuilder snd;
    snd.u32(101).u32(0x00040001).u8(0).u32(201).u32(0).u32(0).u8(0);  // v172: cacheID + uInMemoryMediaSize
    write_node_base(snd, 102);

    BankBuilder sw;
    sw.u32(102);
    write_node_base(sw, 0);
    sw.u8(0).u32(sw_group).u32(sw_val).u8(0);  // eGroupType=Switch
    sw.u32(1).u32(101);                        // children
    sw.u32(1).u32(sw_val).u32(1).u32(101);     // SwitchList: SW_On -> [101]
    sw.u32(1).u32(101).u8(0x02).u32(0).u32(0); // rParams: bContinueAcrossSwitch = 1

    auto add_obj = [](BankBuilder& hirc, std::uint8_t type, const BankBuilder& obj) {
        hirc.u8(type).u32(static_cast<std::uint32_t>(obj.data().size()));
        append_bytes(hirc, obj.data());
    };
    BankBuilder hirc;
    hirc.u32(4);
    add_obj(hirc, 0x10, comp_fx);
    add_obj(hirc, 0x10, eq_fx);
    add_obj(hirc, 0x02, snd);
    add_obj(hirc, 0x06, sw);

    BankBuilder bkhd;
    bkhd.u32(172).u32(7777).u32(0).u32(0).u32(0);
    bkhd.u32(0).u32(0).u32(0).u32(0).u32(0);  // dwSoundBankType + abyBankHash
    BankBuilder bank;
    bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);

    for (const ProjectVersion proj_ver : {ProjectVersion::Wwise2019_2, ProjectVersion::Wwise2023_1}) {
        TempDir dir(proj_ver == ProjectVersion::Wwise2019_2 ? "wq_2025_export_2019" : "wq_2025_export_2023");
        const auto bnk = dir.path / "v172_test.bnk";
        write_raw(bnk, bank.data());

        Workspace ws;
        const InputFile input{bnk, dir.path, FileKind::Bank, true};
        ws.add(load_inputs(std::span(&input, 1), {}, {}));

        ProjectExportOptions opts;
        opts.folder = dir.path / "proj";
        opts.version = proj_ver;
        opts.write_audio = false;
        const auto report = export_project(ws, opts);
        CHECK(report.effects == 2);

        const auto mixer_wwu = read_text(opts.folder / "Actor-Mixer Hierarchy" / "v172_test.wwu");
        CHECK(mixer_wwu.find("<Property Name=\"ContinuePlay\" Type=\"bool\" Value=\"True\"/>") != std::string::npos);

        const auto effects_wwu = read_text(opts.folder / "Effects" / "Default Work Unit.wwu");
        CHECK(effects_wwu.find("ChannelLinkPercentage") == std::string::npos);
        CHECK(effects_wwu.find("GainBand4") == std::string::npos);
        CHECK(effects_wwu.find("<Property Name=\"ProcessLFE\" Type=\"bool\" Value=\"False\"/>") != std::string::npos);
        if (proj_ver == ProjectVersion::Wwise2019_2) {
            CHECK(effects_wwu.find("<Property Name=\"Threshold\" Type=\"Real32\" Value=\"-12\">") != std::string::npos);
            CHECK(effects_wwu.find("<Property Name=\"GainBand3\" Type=\"Real32\">") != std::string::npos);
        } else {
            CHECK(effects_wwu.find("<Property Name=\"PropertyName\" Type=\"string\" Value=\"Threshold\"/>") !=
                  std::string::npos);
            CHECK(effects_wwu.find("<Property Name=\"PropertyName\" Type=\"string\" Value=\"GainBand3\"/>") !=
                  std::string::npos);
        }
    }
}

TEST_CASE("project export strips Wwise 2026 Meter Gain property and RTPC while keeping shared fields") {
    auto write_rtpc = [](BankBuilder& out, std::uint32_t game_param_id, std::uint32_t param_id,
                         std::uint32_t curve_id) {
        out.u32(game_param_id).u8(0).u8(0);  // RTPCID, rtpcType, rtpcAccum
        append_var(out, param_id);
        out.u32(curve_id).u8(0).u16(2);  // eScaling, 2 points
        append_f32(out, 0.0f);
        append_f32(out, 0.0f);
        out.u32(4);
        append_f32(out, 100.0f);
        append_f32(out, 1.0f);
        out.u32(4);
    };

    auto write_u32_at = [](std::vector<std::uint8_t>& buf, std::size_t off, std::uint32_t val) {
        for (std::size_t i = 0; i < 4; ++i) {
            buf[off + i] = static_cast<std::uint8_t>(val >> (i * 8));
        }
    };
    auto write_f32_at = [&](std::vector<std::uint8_t>& buf, std::size_t off, float val) {
        write_u32_at(buf, off, std::bit_cast<std::uint32_t>(val));
    };

    const auto gp_id = wwiser::fnv::hash("GP_MeterOut");
    std::vector<std::uint8_t> meter(40);
    meter[0] = 1;  // MeterMode = RMS
    meter[1] = 0;  // MeterScope = Global
    write_u32_at(meter, 12, gp_id);
    write_f32_at(meter, 16, 0.1f);    // AttackTime
    write_f32_at(meter, 20, 0.2f);    // Hold
    write_f32_at(meter, 24, 0.35f);   // ReleaseTime
    write_f32_at(meter, 28, -48.0f);  // Min
    write_f32_at(meter, 32, 0.0f);    // Max
    write_f32_at(meter, 36, -6.0f);   // Gain (2026-only)

    BankBuilder fx;
    fx.u32(601).u32((129u << 16) | 3u).u32(static_cast<std::uint32_t>(meter.size()));
    append_bytes(fx, meter);
    fx.u8(0);  // uNumBankData
    fx.u16(2);
    write_rtpc(fx, gp_id, 103, 9101);  // ReleaseTime (kept)
    write_rtpc(fx, gp_id, 106, 9102);  // Gain (stripped)
    append_var(fx, 0);
    append_var(fx, 0);
    fx.u16(0);

    BankBuilder hirc;
    hirc.u32(1);
    hirc.u8(0x10).u32(static_cast<std::uint32_t>(fx.data().size()));
    append_bytes(hirc, fx.data());

    BankBuilder bkhd;
    bkhd.u32(176).u32(8888).u32(0).u32(0).u32(0);
    bkhd.u32(30).zeros(16);
    BankBuilder bank;
    bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);

    for (const ProjectVersion proj_ver : {ProjectVersion::Wwise2019_2, ProjectVersion::Wwise2023_1}) {
        TempDir dir(proj_ver == ProjectVersion::Wwise2019_2 ? "wq_2026_meter_2019" : "wq_2026_meter_2023");
        const auto bnk = dir.path / "v176_meter.bnk";
        write_raw(bnk, bank.data());

        Workspace ws;
        const InputFile input{bnk, dir.path, FileKind::Bank, true};
        ws.add(load_inputs(std::span(&input, 1), {}, {}));

        ProjectExportOptions opts;
        opts.folder = dir.path / "proj";
        opts.version = proj_ver;
        opts.write_audio = false;
        const auto report = export_project(ws, opts);
        CHECK(report.effects == 1);

        const auto effects_wwu = read_text(opts.folder / "Effects" / "Default Work Unit.wwu");
        CHECK(effects_wwu.find("<Property Name=\"MeterMode\" Type=\"int32\" Value=\"1\"/>") != std::string::npos);
        CHECK(effects_wwu.find("<GameParameter Name=") != std::string::npos);
        CHECK(effects_wwu.find("Name=\"Gain\"") == std::string::npos);
        CHECK(effects_wwu.find("Value=\"Gain\"") == std::string::npos);
        if (proj_ver == ProjectVersion::Wwise2019_2) {
            CHECK(effects_wwu.find("<Property Name=\"ReleaseTime\" Type=\"Real32\" Value=\"0.35\">") !=
                  std::string::npos);
        } else {
            CHECK(effects_wwu.find("<Property Name=\"PropertyName\" Type=\"string\" Value=\"ReleaseTime\"/>") !=
                  std::string::npos);
        }
    }
}

TEST_CASE("project export reads v46 StateGroup real transitions and omits empty TransitionList") {
    auto write_custom_state = [](BankBuilder& out, std::uint32_t state_id) {
        out.u32(state_id);  // ulStateType
        out.u32(1);         // eHircType = State (v<=48)
        out.u32(24);        // dwSectionSize
        out.u32(state_id);  // ulStateID
        append_f32(out, 0.0f);
        append_f32(out, 0.0f);
        append_f32(out, 0.0f);
        append_f32(out, 0.0f);
        out.u8(2).u8(2).u8(2).u8(2);
    };

    BankBuilder stmg;
    append_f32(stmg, -96.3f);  // fVolumeThreshold
    stmg.u32(2);               // ulNumStateGroups

    // Group 1: 1 custom state + 1 real transition (500 ms).
    stmg.u32(1001).u32(250);
    stmg.u32(1);
    write_custom_state(stmg, 2001);
    stmg.u32(1);
    stmg.u32(2001).u32(2002).u32(500);

    // Group 2: 1 custom state + 0 real transitions (must NOT emit empty <TransitionList/>).
    stmg.u32(1002).u32(100);
    stmg.u32(1);
    write_custom_state(stmg, 2003);
    stmg.u32(0);

    stmg.u32(0);  // ulNumSwitchGroups
    stmg.u32(0);  // ulNumParams

    BankBuilder bkhd;
    bkhd.u32(46).u32(wwiser::fnv::hash("Init")).u32(0).u32(0);
    BankBuilder bank;
    bank.chunk("BKHD", bkhd).chunk("STMG", stmg);

    for (const ProjectVersion proj_ver : {ProjectVersion::Wwise2019_2, ProjectVersion::Wwise2023_1}) {
        TempDir dir(proj_ver == ProjectVersion::Wwise2019_2 ? "wq_v46_states_2019" : "wq_v46_states_2023");
        const auto bnk = dir.path / "Init.bnk";
        write_raw(bnk, bank.data());

        Workspace ws;
        const InputFile input{bnk, dir.path, FileKind::Bank, true};
        ws.add(load_inputs(std::span(&input, 1), {}, {}));
        REQUIRE(ws.banks()[0].root->error_count() == 0);

        ProjectExportOptions opts;
        opts.folder = dir.path / "proj";
        opts.version = proj_ver;
        opts.write_audio = false;
        export_project(ws, opts);

        const auto states_wwu = read_text(opts.folder / "States" / "Default Work Unit.wwu");
        CHECK(states_wwu.find("<TransitionList/>") == std::string::npos);
        CHECK(states_wwu.find("<TransitionList>") != std::string::npos);
        CHECK(states_wwu.find("<Time>0.5</Time>") != std::string::npos);
        CHECK(states_wwu.find("2001") != std::string::npos);
        CHECK(states_wwu.find("2002") != std::string::npos);
    }
}

TEST_CASE("project_versions lists all five supported native export targets") {
    const auto versions = project_versions();
    REQUIRE(versions.size() == 5);
    CHECK(project_version("2019.2") == ProjectVersion::Wwise2019_2);
    CHECK(project_version("2021.1") == ProjectVersion::Wwise2021_1);
    CHECK(project_version("2023.1") == ProjectVersion::Wwise2023_1);
    CHECK(project_version("2024.1") == ProjectVersion::Wwise2024_1);
    CHECK(project_version("2025.1") == ProjectVersion::Wwise2025_1);
    CHECK_FALSE(project_version("2026.1").has_value());
    CHECK_FALSE(project_version("2022.1").has_value());
}

TEST_CASE("adapt_object_schema for 2021.1 moves Music lists into ObjectLists while keeping legacy sections") {
    XmlElement segment("MusicSegment");
    segment.attr("Name", "Seg").attr("ID", "{10000000-0000-4000-8000-000000000001}");
    segment.add("PropertyList");
    segment.add("StingerList")
        .add("MusicStinger")
        .attr("Name", "")
        .attr("ID", "{10000000-0000-4000-8000-000000000002}");
    segment.add("CueList").add("MusicCue").attr("Name", "Entry").attr("ID", "{10000000-0000-4000-8000-000000000003}");
    adapt_object_schema(segment, "", ProjectVersion::Wwise2021_1);

    const std::string xml = xml_document(segment);
    CHECK(xml.find("<StingerList>") == std::string::npos);
    CHECK(xml.find("<CueList>") == std::string::npos);
    CHECK(xml.find("<ObjectList Name=\"Stingers\">") != std::string::npos);
    CHECK(xml.find("<ObjectList Name=\"Cues\">") != std::string::npos);
    CHECK(xml.find("<Local>") != std::string::npos);
}

TEST_CASE("adapt_object_schema for 2025.1 unwraps Local entries and wraps ObjectRef slots as PluginInnerObject") {
    XmlElement msw("MusicSwitchContainer");
    msw.attr("Name", "MSW").attr("ID", "{20000000-0000-4000-8000-000000000001}");
    auto& lists = msw.add("ObjectLists");
    lists.add("ObjectList")
        .attr("Name", "Arguments")
        .add("Reference")
        .add("ObjectRef")
        .attr("Name", "SG")
        .attr("ID", "{20000000-0000-4000-8000-000000000010}");
    auto& entry = lists.add("ObjectList")
                      .attr("Name", "Entries")
                      .add("Reference")
                      .add("Local")
                      .add("MultiSwitchEntry")
                      .attr("Name", "")
                      .attr("ID", "{20000000-0000-4000-8000-000000000002}");
    entry.add("ObjectLists")
        .add("ObjectList")
        .attr("Name", "EntryPath")
        .add("Reference")
        .add("ObjectRef")
        .attr("Name", "ST")
        .attr("ID", "{20000000-0000-4000-8000-000000000011}");

    XmlElement dlg("DialogueEvent");
    dlg.attr("Name", "DLG").attr("ID", "{20000000-0000-4000-8000-000000000020}");
    dlg.add("ObjectLists")
        .add("ObjectList")
        .attr("Name", "Arguments")
        .add("Reference")
        .add("ObjectRef")
        .attr("Name", "SG")
        .attr("ID", "{20000000-0000-4000-8000-000000000010}");

    XmlElement rsc("RandomSequenceContainer");
    rsc.attr("Name", "RSC").attr("ID", "{20000000-0000-4000-8000-000000000030}");
    rsc.add("ObjectLists")
        .add("ObjectList")
        .attr("Name", "Playlist")
        .add("Reference")
        .add("ObjectRef")
        .attr("Name", "S1")
        .attr("ID", "{20000000-0000-4000-8000-000000000031}");

    adapt_object_schema(msw, "", ProjectVersion::Wwise2025_1);
    adapt_object_schema(dlg, "", ProjectVersion::Wwise2025_1);
    adapt_object_schema(rsc, "", ProjectVersion::Wwise2025_1);

    const std::string msw_xml = xml_document(msw);
    CHECK(msw_xml.find("<Local>") == std::string::npos);
    CHECK(msw_xml.find("PluginName=\"MusicArgumentsSlot\" CompanyID=\"0\" PluginID=\"89\"") != std::string::npos);
    CHECK(msw_xml.find("PluginName=\"EntryPathSlot\" CompanyID=\"0\" PluginID=\"88\"") != std::string::npos);
    CHECK(msw_xml.find("Name=\"EntryPathObject\"") != std::string::npos);

    const std::string dlg_xml = xml_document(dlg);
    CHECK(dlg_xml.find("PluginName=\"ArgumentsSlot\" CompanyID=\"0\" PluginID=\"87\"") != std::string::npos);

    const std::string rsc_xml = xml_document(rsc);
    CHECK(rsc_xml.find("PluginName=\"PlaylistSlot\" CompanyID=\"0\" PluginID=\"86\"") != std::string::npos);
    CHECK(rsc_xml.find("Name=\"PlaylistObject\"") != std::string::npos);
}

TEST_CASE("Wwise 2021.1, 2024.1, and 2025.1 exports write correct schema, folders, and 2025 plugin data") {
    auto write_f32_at = [](std::vector<std::uint8_t>& buf, std::size_t off, float val) {
        const auto bits = std::bit_cast<std::uint32_t>(val);
        for (std::size_t i = 0; i < 4; ++i) {
            buf[off + i] = static_cast<std::uint8_t>(bits >> (i * 8));
        }
    };
    auto write_u32_at = [](std::vector<std::uint8_t>& buf, std::size_t off, std::uint32_t val) {
        for (std::size_t i = 0; i < 4; ++i) {
            buf[off + i] = static_cast<std::uint8_t>(val >> (i * 8));
        }
    };

    const auto gp_id = wwiser::fnv::hash("GP_Meter25");
    // 2025.1 4-band Parametric EQ: 19B header + 4 * 14B = 75B.
    std::vector<std::uint8_t> eq(19 + 4 * 14);
    write_f32_at(eq, 0, 0.0f);   // OutputLevel
    eq[4] = 1;                   // ProcessLFE
    eq[10] = 4;                  // uNumBands
    write_u32_at(eq, 11, 0x0Fu); // Bands 1..4 enabled
    for (std::size_t b = 0; b < 4; ++b) {
        const std::size_t base = 19 + b * 14;
        eq[base + 0] = static_cast<std::uint8_t>(b == 0 ? 4 : 6);
        eq[base + 1] = 12;                                  // 12 dB/oct slope
        write_f32_at(eq, base + 2, 100.0f * static_cast<float>(b + 1));
        write_f32_at(eq, base + 6, b == 3 ? 4.5f : 0.0f);  // GainBand4 = +4.5 dB
        write_f32_at(eq, base + 10, 1.0f);
    }

    // 2025.1 Compressor: 31B with ChannelLinkPercentage = 55.
    std::vector<std::uint8_t> comp(31);
    write_f32_at(comp, 0, -10.0f);  // Threshold
    write_f32_at(comp, 4, 4.0f);    // Ratio
    write_f32_at(comp, 8, 0.01f);   // Attack
    write_f32_at(comp, 12, 0.1f);   // Release
    write_f32_at(comp, 16, 0.0f);   // OutputGain
    write_f32_at(comp, 20, 55.0f);  // ChannelLinkPercentage
    comp[24] = 1;                   // ProcessLFE
    comp[25] = 0;                   // ChannelLink

    // 2026.1 Meter (v176): 40B with Gain offset (-6 dB) that 2025.1 must filter out.
    std::vector<std::uint8_t> meter(40);
    meter[0] = 1;
    write_u32_at(meter, 12, gp_id);
    write_f32_at(meter, 24, 0.35f);
    write_f32_at(meter, 28, -48.0f);
    write_f32_at(meter, 36, -6.0f);

    auto make_fx = [](std::uint32_t id, std::uint32_t fx_id, const std::vector<std::uint8_t>& block) {
        BankBuilder fx;
        fx.u32(id).u32(fx_id).u32(static_cast<std::uint32_t>(block.size()));
        append_bytes(fx, block);
        fx.u8(0).u16(0);
        append_var(fx, 0);
        append_var(fx, 0);
        fx.u16(0);
        return fx;
    };
    auto add_obj = [](BankBuilder& hirc, std::uint8_t type, const BankBuilder& obj) {
        hirc.u8(type).u32(static_cast<std::uint32_t>(obj.data().size()));
        append_bytes(hirc, obj.data());
    };

    BankBuilder hirc;
    hirc.u32(3);
    add_obj(hirc, 0x10, make_fx(701, (105u << 16) | 3u, eq));
    add_obj(hirc, 0x10, make_fx(702, (108u << 16) | 3u, comp));
    add_obj(hirc, 0x10, make_fx(703, (129u << 16) | 3u, meter));

    BankBuilder bkhd;
    bkhd.u32(176).u32(9999).u32(0).u32(0).u32(0);
    bkhd.u32(30).zeros(16);
    BankBuilder bank;
    bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);

    const std::array targets{
        std::pair{ProjectVersion::Wwise2021_1, std::string_view("103")},
        std::pair{ProjectVersion::Wwise2024_1, std::string_view("123")},
        std::pair{ProjectVersion::Wwise2025_1, std::string_view("133")},
    };
    for (const auto [ver, schema] : targets) {
        TempDir dir(std::format("wq_export_{}", schema));
        const auto bnk = dir.path / "v176_mix.bnk";
        write_raw(bnk, bank.data());

        Workspace ws;
        const InputFile input{bnk, dir.path, FileKind::Bank, true};
        ws.add(load_inputs(std::span(&input, 1), {}, {}));

        ProjectExportOptions opts;
        opts.folder = dir.path / "proj";
        opts.version = ver;
        opts.write_audio = false;
        const auto report = export_project(ws, opts);
        CHECK(report.effects == (ver == ProjectVersion::Wwise2025_1 ? 3 : 2));

        const auto wproj = read_text(opts.folder / "proj.wproj");
        CHECK(wproj.find(std::format("SchemaVersion=\"{}\"", schema)) != std::string::npos);
        CHECK(std::filesystem::exists(opts.folder / "Metadata" / "Default Work Unit.wwu"));

        const auto effects = read_text(opts.folder / "Effects" / "Default Work Unit.wwu");
        if (ver == ProjectVersion::Wwise2021_1) {
            CHECK(wproj.find("Copy Streamed Files") != std::string::npos);
            CHECK(wproj.find("<EnvironmentalSettings>") != std::string::npos);
            CHECK(effects.find("ChannelLinkPercentage") == std::string::npos);
            CHECK(effects.find("GainBand4") == std::string::npos);
            CHECK(effects.find("<GameParameter Name=") != std::string::npos);
        } else if (ver == ProjectVersion::Wwise2024_1) {
            CHECK(wproj.find("Copy Streamed Files") == std::string::npos);
            CHECK(wproj.find("<EnvironmentalSettings>") != std::string::npos);
            CHECK(effects.find("ChannelLinkPercentage") == std::string::npos);
            CHECK(effects.find("GainBand4") == std::string::npos);
            CHECK(effects.find("<GameParameter Name=") != std::string::npos);
        } else {
            CHECK(wproj.find("Copy Streamed Files") == std::string::npos);
            CHECK(wproj.find("<EnvironmentalSettings>") == std::string::npos);
            CHECK(wproj.find("<EnvironmentalCurves Name=\"Project Environmental Curves\"") != std::string::npos);
            CHECK(std::filesystem::exists(opts.folder / "Containers" / "Default Work Unit.wwu"));
            CHECK(std::filesystem::exists(opts.folder / "Busses" / "Default Work Unit.wwu"));
            CHECK(std::filesystem::exists(opts.folder / "Devices" / "Default Work Unit.wwu"));
            CHECK(std::filesystem::exists(opts.folder / "Sidechain Mixes" / "Default Work Unit.wwu"));
            const auto atten = read_text(opts.folder / "Attenuations" / "Default Work Unit.wwu");
            CHECK(atten.find("Name=\"Project Environmental Curves\"") != std::string::npos);
            CHECK(atten.find("<DualShelfUsage>") != std::string::npos);
            CHECK(atten.find("<TransmissionDSFUsage>") != std::string::npos);
            CHECK(effects.find("<Property Name=\"NumBands\" Type=\"int32\" Value=\"4\"/>") != std::string::npos);
            CHECK(effects.find("<Property Name=\"GainBand4\" Type=\"Real32\" Value=\"4.5\"/>") != std::string::npos);
            CHECK(effects.find("<Property Name=\"ChannelLinkPercentage\" Type=\"Real32\" Value=\"55\"/>") !=
                  std::string::npos);
            CHECK(effects.find("<Reference Name=\"GameParameter\">") != std::string::npos);
            CHECK(effects.find("Name=\"Gain\"") == std::string::npos);
        }
    }
}
