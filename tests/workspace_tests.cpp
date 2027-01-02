#include "core/block_value.h"
#include "core/effects.h"
#include "core/files.h"
#include "core/linked_files.h"
#include "core/loader.h"
#include "core/mod_project.h"
#include "core/plugin_layouts.h"
#include "core/property_table.h"
#include "core/reflect.h"
#include "core/soundseed_air.h"
#include "core/variants.h"
#include "core/workspace.h"
#include "core/zip_archive.h"

#include <wwiser/bank_edit.h>
#include <wwiser/finder.h>
#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>
#include <wwiser/package.h>
#include <wwiser/parser.h>
#include <wwiser/writer.h>

#include "../external/wwiserlib/tests/bank_builder.h"
#include "../external/wwiserlib/tests/sample_banks.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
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
    explicit TempDir(const char* name) : path(fs::temp_directory_path() / name) {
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

void append_bytes(BankBuilder& builder, std::span<const std::uint8_t> bytes) {
    for (const std::uint8_t byte : bytes) {
        builder.u8(byte);
    }
}

void append_f32(BankBuilder& builder, float value) {
    builder.u32(std::bit_cast<std::uint32_t>(value));
}

// Builds a v135 bank containing:
// - Random container 3001 with sounds 4001 (media 5001) and 4002 (media 5002)
// - Switch container 3002 with switches 111 and 222, playing 4003 (media 5003) under switch 111
// - Random container 3003 with sound 4004 (media 5004)
// - DIDX/DATA holding 5001..5004
std::vector<std::uint8_t> switch_and_random_bank(std::uint32_t bank_id = 1234, std::uint32_t language_hash = 0) {
    auto sound_body = [](std::uint32_t id, std::uint32_t media_id, std::uint32_t parent_id, std::uint32_t size) {
        BankBuilder data;
        data.u32(id).u32(0x00040001).u8(0).u32(media_id).u32(size).u8(0);
        data.u8(0).u8(0).u8(0).u32(0).u32(parent_id).u8(0);
        data.u8(0).u8(0);                     // empty property bundles
        data.u8(0);                           // positioning
        data.u8(0).u32(0);                    // aux sends
        data.u8(0).u8(0).u16(0).u8(0).u8(0);  // advanced settings
        data.u8(0).u8(0);                     // StateChunk
        data.u16(0);                          // InitialRTPC
        return data;
    };
    auto base_params = [](std::uint32_t id) {
        BankBuilder data;
        data.u32(id);
        data.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
        data.u8(0).u8(0);
        data.u8(0);
        data.u8(0).u32(0);
        data.u8(0).u8(0).u16(0).u8(0).u8(0);
        data.u8(0).u8(0);
        data.u16(0);
        return data;
    };
    auto add_obj = [](BankBuilder& hirc, std::uint8_t type, const BankBuilder& body) {
        hirc.u8(type).u32(static_cast<std::uint32_t>(body.data().size()));
        append_bytes(hirc, body.data());
    };
    auto add_random = [&](BankBuilder& hirc, std::uint32_t id, const std::vector<std::uint32_t>& children) {
        auto body = base_params(id);
        body.u16(0).u16(0).u16(0);            // sLoopCount, Min, Max
        append_f32(body, 0.0f);               // fTransitionTime
        append_f32(body, 0.0f);               // fTransitionTimeModMin
        append_f32(body, 0.0f);               // fTransitionTimeModMax
        body.u16(0).u8(0).u8(0).u8(0).u8(0);  // wAvoidRepeatCount, modes, byBitVector
        body.u32(static_cast<std::uint32_t>(children.size()));
        for (const auto child : children) {
            body.u32(child);
        }
        body.u16(static_cast<std::uint16_t>(children.size()));
        for (const auto child : children) {
            body.u32(child).u32(50000);
        }
        add_obj(hirc, 0x05, body);
    };
    auto add_switch = [&](BankBuilder& hirc, std::uint32_t id, std::uint32_t child1, std::uint32_t child2) {
        auto body = base_params(id);
        body.u8(0).u32(777).u32(111).u8(0);
        body.u32(2).u32(child1).u32(child2);
        body.u32(2);
        // Switch 111 -> [child1, child2]
        body.u32(111).u32(2).u32(child1).u32(child2);
        // Switch 222 -> []
        body.u32(222).u32(0);
        // Switch params for child1 and child2
        body.u32(2);
        body.u32(child1).u8(0).u8(0);
        append_f32(body, 0.0f);
        append_f32(body, 0.0f);
        body.u32(child2).u8(0).u8(0);
        append_f32(body, 0.0f);
        append_f32(body, 0.0f);
        add_obj(hirc, 0x06, body);
    };

    const std::vector<std::uint8_t> wem(16, 0x11);
    BankBuilder didx;
    BankBuilder data_chunk;
    const std::uint32_t ids[] = {5001, 5002, 5003, 5004, 5005};
    for (const auto id : ids) {
        didx.u32(id)
            .u32(static_cast<std::uint32_t>(data_chunk.data().size()))
            .u32(static_cast<std::uint32_t>(wem.size()));
        append_bytes(data_chunk, wem);
    }

    BankBuilder hirc;
    hirc.u32(8);
    add_obj(hirc, 0x02, sound_body(4001, 5001, 3001, 16));
    add_obj(hirc, 0x02, sound_body(4002, 5002, 3001, 16));
    add_obj(hirc, 0x02, sound_body(4003, 5003, 3002, 16));
    add_obj(hirc, 0x02, sound_body(4004, 5004, 3003, 16));
    add_obj(hirc, 0x02, sound_body(4005, 5005, 3002, 16));
    add_random(hirc, 3001, {4001, 4002});
    add_switch(hirc, 3002, 4003, 4005);
    add_random(hirc, 3003, {4004});

    BankBuilder bkhd;
    bkhd.u32(135).u32(bank_id).u32(language_hash).u32(0).u32(0);

    BankBuilder bank;
    bank.chunk("BKHD", bkhd);
    bank.chunk("DIDX", didx);
    bank.chunk("DATA", data_chunk);
    bank.chunk("HIRC", hirc);
    return bank.data();
}

std::vector<std::uint8_t> localized_package(const std::vector<std::uint8_t>& bank_bytes, std::uint32_t bank_id) {
    // Language map: count=2, sfx=0, ru=1.
    BankBuilder langs;
    langs.u32(2);
    const std::uint32_t sfx_off = 4 + 2 * 8;
    const std::uint32_t ru_off = sfx_off + 4;
    langs.u32(sfx_off).u32(0);
    langs.u32(ru_off).u32(1);
    langs.u8('s').u8('f').u8('x').u8('\0');
    langs.u8('r').u8('u').u8('\0').u8('\0');

    BankBuilder banks_table;
    banks_table.u32(1);
    const std::uint32_t header_size = static_cast<std::uint32_t>(5 * 4 + langs.data().size() + (4 + 20) + 4 + 4);
    const std::uint32_t data_offset = 8 + header_size;
    banks_table.u32(bank_id).u32(1).u32(static_cast<std::uint32_t>(bank_bytes.size())).u32(data_offset).u32(1);

    BankBuilder empty;
    empty.u32(0);

    BankBuilder pck;
    pck.tag("AKPK").u32(header_size).u32(1);
    pck.u32(static_cast<std::uint32_t>(langs.data().size()));
    pck.u32(static_cast<std::uint32_t>(banks_table.data().size()));
    pck.u32(4).u32(4);
    append_bytes(pck, langs.data());
    append_bytes(pck, banks_table.data());
    append_bytes(pck, empty.data());
    append_bytes(pck, empty.data());
    append_bytes(pck, bank_bytes);
    return pck.data();
}

}  // namespace

TEST_CASE("Workspace::save preserves edits for ModFolder targeting source folder and preloads hardlinks") {
    TempDir dir("wq_workspace_save_test");
    const auto pck_path = dir.path / "Test.pck";
    const auto bank_bytes = switch_and_random_bank(1234, 0);
    write_raw(pck_path, localized_package(bank_bytes, 1234));

    Workspace workspace;
    const InputFile inputs[] = {{pck_path, dir.path, FileKind::Package, true}};
    workspace.add(load_inputs(inputs, {}, {}));
    const auto packed_inputs = workspace.packed_bank_inputs(0);
    REQUIRE(packed_inputs.size() == 1);
    workspace.add(load_packed_banks(packed_inputs, {}, {}));
    const auto* packed_sound = hirc_object(*workspace.banks()[0].root, 4001);
    REQUIRE(packed_sound != nullptr);
    workspace.add_property(*packed_sound, "Volume", -3.0);
    REQUIRE(workspace.packages()[0].package->source().empty() == false);

    SaveOptions options;
    options.target = SaveTarget::ModFolder;
    options.folder = dir.path;  // same folder as source!
    options.keep_structure = false;
    options.verify = true;
    const auto report = workspace.save(options);
    CHECK(report.errors.empty());
    REQUIRE(report.written.size() == 1);
    CHECK(workspace.packages()[0].package->edited());
    CHECK(workspace.packages()[0].package->source().empty());

    // Hardlink aliasing test on a disk-backed bank.
    const auto bnk_path = dir.path / "Orig.bnk";
    const auto alias_path = dir.path / "Alias.bnk";
    write_raw(bnk_path, bank_bytes);
    std::error_code link_error;
    fs::create_hard_link(bnk_path, alias_path, link_error);
    if (!link_error) {
        Workspace bank_ws;
        const InputFile bank_inputs[] = {{alias_path, dir.path, FileKind::Bank, true}};
        bank_ws.add(load_inputs(bank_inputs, {}, {}));
        REQUIRE(bank_ws.banks()[0].root->reader().disk().has_value());
        // Overwrite via Orig.bnk path: Workspace must preload Alias.bnk first.
        const auto* sound = hirc_object(*bank_ws.banks()[0].root, 4001);
        REQUIRE(sound != nullptr);
        bank_ws.set_field(*wwiser::find_field(*sound, "DirectParentID"), std::int64_t{3003});
        SaveOptions in_place;
        in_place.target = SaveTarget::InPlace;
        in_place.verify = true;
        const auto bnk_report = bank_ws.save(in_place);
        CHECK(bnk_report.errors.empty());
    }

    // Atomic temp cleanup: write_bytes leaves no .part file; failed ZipWriter leaves no .part file.
    const auto out_bin = dir.path / "sample.bin";
    const std::vector<std::uint8_t> payload{1, 2, 3, 4};
    write_bytes(out_bin, payload);
    CHECK(read_bytes(out_bin) == payload);
    {
        ZipWriter writer(dir.path / "aborted.wqmod");
        writer.add("a.txt", payload, false);
        // intentionally not calling finish()
    }
    for (const auto& entry_it : fs::directory_iterator(dir.path)) {
        CHECK(entry_it.path().extension() != ".part");
    }
}

TEST_CASE("Media replacements do not cross ChangeKind::Structure barriers") {
    TempDir dir("wq_media_barrier_test");
    const auto bnk_path = dir.path / "Barrier.bnk";
    write_raw(bnk_path, switch_and_random_bank());

    Workspace ws;
    const InputFile inputs[] = {{bnk_path, dir.path, FileKind::Bank, true}};
    ws.add(load_inputs(inputs, {}, {}));

    const auto v0 = ws.media_bytes(*ws.preferred_copy(5001));
    std::vector<std::uint8_t> v1(v0.size(), 0x22);
    REQUIRE(ws.replace_media(5001, v1, {}) == 1);
    REQUIRE(ws.changes().size() == 1);

    // Structure edit captures v1 inside bank_before.
    const auto* sound = hirc_object(*ws.banks()[0].root, 4001);
    REQUIRE(sound != nullptr);
    ws.add_property(*sound, "Volume", -3.0);
    REQUIRE(ws.changes().size() == 2);

    // Replacing v1 -> v0 after the barrier must NOT erase Change 0.
    REQUIRE(ws.replace_media(5001, v0, {}) == 1);
    REQUIRE(ws.changes().size() == 3);
    REQUIRE(ws.media_bytes(*ws.preferred_copy(5001)) == v0);

    // Revert in reverse order restores v0 cleanly without losing Change 0.
    ws.revert(2);
    CHECK(ws.media_bytes(*ws.preferred_copy(5001)) == v1);
    ws.revert(1);
    CHECK(ws.media_bytes(*ws.preferred_copy(5001)) == v1);
    ws.revert(0);
    CHECK(ws.media_bytes(*ws.preferred_copy(5001)) == v0);
    CHECK(ws.changes().empty());
}

TEST_CASE("ChildMoved round-trip to a different switch is not cancelled") {
    TempDir dir("wq_switch_cancel_test");
    const auto bnk_path = dir.path / "Switch.bnk";
    write_raw(bnk_path, switch_and_random_bank());

    Workspace ws;
    const InputFile inputs[] = {{bnk_path, dir.path, FileKind::Bank, true}};
    ws.add(load_inputs(inputs, {}, {}));

    const auto move = [&](std::int64_t child_id, std::int64_t to_id, std::optional<std::int64_t> sw) {
        const auto* child = hirc_object(*ws.banks()[0].root, child_id);
        const auto* to = hirc_object(*ws.banks()[0].root, to_id);
        REQUIRE(child != nullptr);
        REQUIRE(to != nullptr);
        ws.move_child(*child, *to, sw);
    };

    // Move 4003 from Switch 3002 (switch 111) -> Random 3001 -> Switch 3002 (switch 222).
    move(4003, 3001, std::nullopt);
    move(4003, 3002, 222);
    CHECK(ws.changes().size() == 2);

    // Verify 4003 is played by switch 222, not discarded back to 111.
    const auto* sw_obj = hirc_object(*ws.banks()[0].root, 3002);
    REQUIRE(sw_obj != nullptr);
    const auto* list = wwiser::find_object(*sw_obj, "SwitchCntrInitialValues");
    REQUIRE(list != nullptr);
    bool under_222 = false;
    for (const auto* child : list->children()) {
        if (child->kind() == wwiser::NodeKind::List && child->name() == "SwitchList") {
            for (const auto* item : child->children()) {
                const auto* id_f = wwiser::direct_field(static_cast<const wwiser::Object&>(*item), "ulSwitchID");
                if (id_f && id_f->int_value() == 222) {
                    for (const auto* sub : item->children()) {
                        if (sub->kind() == wwiser::NodeKind::Object && sub->name() == "NodeList") {
                            under_222 = !sub->children().empty();
                        }
                    }
                }
            }
        }
    }
    CHECK(under_222);
}

TEST_CASE("Localized packed banks round-trip through wqmod format 4") {
    TempDir dir("wq_localized_pck_test");
    const auto pck_path = dir.path / "Voices.pck";
    const auto ru_hash = wwiser::fnv::hash("ru");
    const auto bank_bytes = switch_and_random_bank(9001, ru_hash);
    write_raw(pck_path, localized_package(bank_bytes, 9001));

    Workspace ws;
    const InputFile inputs[] = {{pck_path, dir.path, FileKind::Package, true}};
    ws.add(load_inputs(inputs, {}, {}));
    const auto packed_inputs = ws.packed_bank_inputs(0);
    REQUIRE(packed_inputs.size() == 1);
    ws.add(load_packed_banks(packed_inputs, {}, {}));

    const auto* sound = hirc_object(*ws.banks()[0].root, 4001);
    REQUIRE(sound != nullptr);
    ws.add_property(*sound, "Volume", -6.0);

    const auto project_file = dir.path / "localized.wqmod";
    std::vector<fs::path> missing_sources;
    ProjectSource source;
    source.game_folder = dir.path;
    save_mod_project(ws, source, project_file, missing_sources);

    ZipReader reader(project_file);
    const auto project = read_mod_project(reader, project_file);
    CHECK(project.format == kModProjectFormat);
    CHECK(project.format == 4);

    Workspace reopened;
    reopened.add(load_inputs(project_inputs(project), {}, {}));
    const auto missing = missing_packed_banks(reopened, project);
    REQUIRE(missing.size() == 1);
    reopened.add(load_packed_banks(missing, {}, {}));

    const auto results = apply_mod_project(reopened, project, reader, {});
    REQUIRE(results.size() == 1);
    CHECK(results[0].status == ApplyStatus::Applied);
    CHECK(results[0].reason == ApplyReason::None);
}

namespace {

std::vector<std::uint8_t> streamed_sound_package(std::uint32_t sound_id, const std::vector<std::uint8_t>& wem) {
    BankBuilder langs;
    langs.u32(1).u32(12).u32(0).u8('s').u8('f').u8('x').u8('\0');

    BankBuilder empty;
    empty.u32(0);

    BankBuilder sounds;
    sounds.u32(1);
    const std::uint32_t header_size = static_cast<std::uint32_t>(5 * 4 + langs.data().size() + 4 + (4 + 20) + 4);
    const std::uint32_t data_offset = 8 + header_size;
    sounds.u32(sound_id).u32(1).u32(static_cast<std::uint32_t>(wem.size())).u32(data_offset).u32(0);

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
}

}  // namespace

TEST_CASE("sourceID field edit before package UnusedMediaRemoved is not erased") {
    TempDir dir("wq_source_blocker_test");
    const auto bnk_path = dir.path / "Src.bnk";
    const auto pck_path = dir.path / "Src.pck";
    auto bank_bytes = switch_and_random_bank();
    write_raw(bnk_path, bank_bytes);
    write_raw(pck_path, streamed_sound_package(5009, std::vector<std::uint8_t>(16, 0x33)));

    Workspace ws;
    const InputFile inputs[] = {
        {bnk_path, dir.path, FileKind::Bank, true},
        {pck_path, dir.path, FileKind::Package, true},
    };
    ws.add(load_inputs(inputs, {}, {}));

    // Point sound 4001 at streamed 5009 first, then detach 5009 -> 5001 (Change 0).
    const auto* sound = hirc_object(*ws.banks()[0].root, 4001);
    REQUIRE(sound != nullptr);
    const auto* src_field = wwiser::find_field(*sound, "sourceID");
    REQUIRE(src_field != nullptr);
    ws.set_field(*src_field, std::int64_t{5009});
    ws.save({.target = SaveTarget::InPlace, .verify = false});

    sound = hirc_object(*ws.banks()[0].root, 4001);
    src_field = wwiser::find_field(*sound, "sourceID");
    ws.set_field(*src_field, std::int64_t{5001});
    REQUIRE(ws.changes().size() == 1);

    REQUIRE(ws.remove_unused_media({FileKind::Package, 0}, 5009, 0));
    REQUIRE(ws.changes().size() == 2);

    // Editing sourceID back to 5009 must NOT erase Change 0 (which precedes UnusedMediaRemoved).
    sound = hirc_object(*ws.banks()[0].root, 4001);
    src_field = wwiser::find_field(*sound, "sourceID");
    ws.set_field(*src_field, std::int64_t{5009});
    REQUIRE(ws.changes().size() == 3);
    CHECK(ws.changes()[0].kind == ChangeKind::Field);
    CHECK(ws.changes()[1].structure == StructureEdit::UnusedMediaRemoved);
    CHECK(ws.changes()[2].kind == ChangeKind::Field);
}

TEST_CASE("drop_undone does not reorder VariantRemoved after package UnusedMediaRemoved") {
    TempDir dir("wq_drop_undone_order_test");
    const auto bnk_path = dir.path / "Order.bnk";
    const auto pck_path = dir.path / "Order.pck";
    write_raw(bnk_path, switch_and_random_bank());
    write_raw(pck_path, streamed_sound_package(5009, std::vector<std::uint8_t>(16, 0x44)));

    Workspace ws;
    const InputFile inputs[] = {
        {bnk_path, dir.path, FileKind::Bank, true},
        {pck_path, dir.path, FileKind::Package, true},
    };
    ws.add(load_inputs(inputs, {}, {}));

    // Attach 5009 to sound 4002 as a baseline so removing 4002 detaches streamed 5009.
    const auto* sound2 = hirc_object(*ws.banks()[0].root, 4002);
    REQUIRE(sound2 != nullptr);
    ws.set_field(*wwiser::find_field(*sound2, "sourceID"), std::int64_t{5009});
    ws.save({.target = SaveTarget::InPlace, .verify = false});

    // 0: ChildMoved 4003 from Switch 3002 -> Random 3003.
    ws.move_child(*hirc_object(*ws.banks()[0].root, 4003), *hirc_object(*ws.banks()[0].root, 3003), std::nullopt);
    // 1: VariantRemoved 4002 from Random 3001 (detaches streamed 5009).
    ws.remove_variant(*hirc_object(*ws.banks()[0].root, 3001), *hirc_object(*ws.banks()[0].root, 4002), false);
    // 2: UnusedMediaRemoved 5009 from package.
    REQUIRE(ws.remove_unused_media({FileKind::Package, 0}, 5009, 0));
    // 3: Inverse ChildMoved 4003 back to Switch 3002 (switch 111).
    ws.move_child(*hirc_object(*ws.banks()[0].root, 4003), *hirc_object(*ws.banks()[0].root, 3002), 111);

    std::optional<std::size_t> removed_variant;
    std::optional<std::size_t> removed_media;
    for (std::size_t i = 0; i < ws.changes().size(); ++i) {
        if (ws.changes()[i].kind == ChangeKind::Structure &&
            ws.changes()[i].structure == StructureEdit::VariantRemoved) {
            removed_variant = i;
        }
        if (ws.changes()[i].kind == ChangeKind::Structure &&
            ws.changes()[i].structure == StructureEdit::UnusedMediaRemoved) {
            removed_media = i;
        }
    }
    REQUIRE(removed_variant.has_value());
    REQUIRE(removed_media.has_value());
    CHECK(*removed_variant < *removed_media);
}

TEST_CASE("Cross-platform wqmod paths and case-insensitive file_key work on all platforms") {
    const fs::path project_file = fs::temp_directory_path() / "proj" / "test.wqmod";
    CHECK(project_path("D:/Game/audio", project_file) == fs::path("D:/Game/audio").lexically_normal());
    CHECK(project_path("D:\\Game\\audio", project_file) == fs::path("D:/Game/audio").lexically_normal());
    CHECK(project_path("/home/user/game/audio", project_file) == fs::path("/home/user/game/audio").lexically_normal());

    const fs::path game_folder = fs::path("/home/user/game");
    CHECK(game_file_path(game_folder, {"D:/Other/Test.bnk"}) == fs::path("D:/Other/Test.bnk").lexically_normal());
    CHECK(game_file_path(game_folder, {"D:\\Other\\Test.bnk"}) == fs::path("D:/Other/Test.bnk").lexically_normal());
    CHECK(game_file_path(game_folder, {"res/Test.bnk"}) == (game_folder / "res/Test.bnk").lexically_normal());

    // file_key ignores case for cross-platform project/report matching.
    CHECK(file_key(fs::temp_directory_path() / "Audio" / "TestBank.BNK") ==
          file_key(fs::temp_directory_path() / "audio" / "testbank.bnk"));

    // project_inputs treats Windows drive paths as absolute even when whole_folder is true.
    TempDir dir("wq_cross_platform_wqmod");
    const auto bnk_path = dir.path / "Sample.bnk";
    const auto wav_source = dir.path / "sub" / "sound.wav";
    write_raw(bnk_path, switch_and_random_bank());
    write_raw(wav_source, std::vector<std::uint8_t>(16, 0x55));

    ModProject project;
    project.whole_folder = true;
    project.game_folder = dir.path;
    project.files.push_back({"D:/NonExistent/Extra.bnk"});
    // Ensure project_inputs does not prepend game_folder to D:/NonExistent/Extra.bnk.
    const auto collected = project_inputs(project);
    REQUIRE(collected.size() == 2);
    CHECK(file_key(collected[0].file) == file_key(bnk_path));
    CHECK(collected[1].file == fs::path("D:/NonExistent/Extra.bnk").lexically_normal());

    // record.source_path saves forward slashes.
    Workspace ws;
    const InputFile inputs[] = {{bnk_path, dir.path, FileKind::Bank, true}};
    ws.add(load_inputs(inputs, {}, {}));
    REQUIRE(ws.replace_media(5001, std::vector<std::uint8_t>(16, 0x77), wav_source) == 1);
    const auto wqmod_path = dir.path / "paths.wqmod";
    std::vector<fs::path> missing;
    save_mod_project(ws, {.game_folder = dir.path}, wqmod_path, missing);
    ZipReader reader(wqmod_path);
    const auto reread = read_mod_project(reader, wqmod_path);
    REQUIRE(reread.changes.size() == 1);
    CHECK(reread.changes[0].source_path.find('\\') == std::string::npos);
    CHECK(reread.changes[0].source_path.find('/') != std::string::npos);
}

TEST_CASE("Reflect v135 +200 dB round-trips and block_params validates Reflect limits") {
    auto make_reflect_block = [](std::uint16_t count0, float stored_y0) {
        std::vector<std::uint8_t> block(56, 0);
        auto put16 = [&](std::uint16_t v) {
            block.push_back(static_cast<std::uint8_t>(v));
            block.push_back(static_cast<std::uint8_t>(v >> 8));
        };
        auto put32 = [&](std::uint32_t v) {
            for (int i = 0; i < 4; ++i) {
                block.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
            }
        };
        put16(8);
        for (std::uint16_t id = 0; id < 8; ++id) {
            const std::uint16_t count = id == 0 ? count0 : 2;
            const float y = id == 0 ? stored_y0 : 0.0f;
            put16(id);
            put16(0);
            put16(count);
            for (std::uint16_t p = 0; p < count; ++p) {
                const float x = count > 1 ? static_cast<float>(p) / static_cast<float>(count - 1) : 0.0f;
                put32(std::bit_cast<std::uint32_t>(x));
                put32(std::bit_cast<std::uint32_t>(y));
                put32(4);  // Linear
            }
        }
        return block;
    };

    const auto valid = make_reflect_block(2, 0.0f);
    const auto* layout = plugin_layout(kReflect, 0, 135);
    REQUIRE(layout != nullptr);
    CHECK(plugin_layout(kReflect, 0, 140) != nullptr);
    CHECK(plugin_layout(kReflect, 0, 150) == nullptr);
    CHECK_FALSE(block_params(*layout, valid, false).empty());
    CHECK(block_params(*layout, valid, true).empty());

    // +200 dB corresponds to stored_y == 1.0f.
    const ReflectPoint plus200[] = {{0.0f, 1.0f, 4}, {1.0f, 0.0f, 4}};
    const auto edited = replace_reflect_curve(valid, 0, plus200);
    const auto parsed = reflect_curves(edited);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->front().authored().points[0].y == 200.0);

    // Reject invalid dB stored_y and point count exceeding kReflectMaxPoints.
    const auto invalid_db = make_reflect_block(2, 2.0f);
    CHECK_FALSE(reflect_curves(invalid_db).has_value());
    CHECK(block_params(*layout, invalid_db, false).empty());

    const auto too_many = make_reflect_block(static_cast<std::uint16_t>(kReflectMaxPoints + 1), 0.0f);
    CHECK_FALSE(reflect_curves(too_many).has_value());
    CHECK(block_params(*layout, too_many, false).empty());
}

TEST_CASE("Wwise 2025 EQ exposes the active band records and their own RTPC ids") {
    constexpr auto fx = (105 << 16) | kPluginEffect;
    const auto* eq = plugin_layout(fx, 61, 172);
    REQUIRE(eq);
    REQUIRE(param_by_rtpc_id(*eq, 303));
    CHECK(param_by_rtpc_id(*eq, 303)->name == "GainBand3");
    CHECK(param_by_rtpc_id(*eq, 11) == nullptr);
    REQUIRE(param_by_rtpc_id(*eq, 104));
    REQUIRE(param_by_rtpc_id(*eq, 104)->edit.range.has_value());
    CHECK(param_by_rtpc_id(*eq, 104)->edit.range->min == 0.025);
    for (unsigned count : {1u, 2u, 3u, 8u}) {
        std::vector<std::uint8_t> block(19 + count * 14);
        block[10] = static_cast<std::uint8_t>(count);
        block[11] = static_cast<std::uint8_t>(1u << (count - 1));
        for (unsigned i = 0; i < count; ++i) {
            block[19 + i * 14] = 6;
            block[20 + i * 14] = 12;
        }
        block[27] = 0x40;
        block[28] = 0x40;  // gain = 3.0f
        const auto values = decode_params(*eq, block);
        REQUIRE(values);
        REQUIRE(values->size() == count * 5 + 2);
        CHECK(values->at(1).value == 3.0);
        CHECK(values->at(4).value == (count == 1 ? 1 : 0));
        CHECK(values->at(count * 5 - 1).value == 1);
        CHECK(values->at(count * 5 - 1).param->rtpc_id == static_cast<int>(100 * count));
        CHECK(values->at(count * 5).param->name == "OutputLevel");
        block[15] = 1;
        CHECK_FALSE(decode_params(*eq, block));
        block[15] = 0;
        block.pop_back();
        CHECK_FALSE(decode_params(*eq, block));
    }
    const std::vector<std::uint8_t> old_block(56);
    REQUIRE(plugin_layout(fx, 56, 154));
    CHECK(decode_params(*plugin_layout(fx, 56, 154), old_block));
    CHECK_FALSE(decode_params(*plugin_layout(fx, 56, 172), old_block));
}

TEST_CASE("Wwise 2025 Meter separates mode and scope and decodes the ballistic parameter order") {
    constexpr auto fx = (129 << 16) | kPluginEffect;
    const auto* meter = plugin_layout(fx, 32, 172);
    REQUIRE(meter);
    REQUIRE(params_size(*meter) == 32);
    std::vector<std::uint8_t> block(32);
    block[0] = 1;
    block[6] = 1;
    block[8] = 42;
    block[18] = 0x80;
    block[19] = 0x3f;
    const auto values = decode_params(*meter, block);
    REQUIRE(values);
    for (const auto& item : *values) {
        const auto id = item.param->rtpc_id;
        if (id == -1) {
            CHECK(item.value == 42);
        } else {
            CHECK(item.value == ((id == 0 || id == 3 || id == 102) ? 1 : 0));
        }
    }
    REQUIRE(param_by_rtpc_id(*meter, 102));
    CHECK(param_by_rtpc_id(*meter, 102)->name == "Hold");
    block[2] = 1;
    CHECK_FALSE(decode_params(*meter, block));
    block.resize(28);
    CHECK_FALSE(decode_params(*plugin_layout(fx, 28, 172), block));
}

TEST_CASE("Wwise 2025 Compressor and Expander decode 26- and 31-byte blocks and reject sidechains") {
    auto write_f32 = [](std::vector<std::uint8_t>& out, std::size_t offset, float value) {
        const auto bits = std::bit_cast<std::uint32_t>(value);
        for (std::size_t i = 0; i < 4; ++i) {
            out[offset + i] = static_cast<std::uint8_t>(bits >> (i * 8));
        }
    };
    for (const std::int64_t plugin_num : {108, 109}) {
        const auto fx = (plugin_num << 16) | kPluginEffect;
        const auto* layout_31 = plugin_layout(fx, 31, 172);
        const auto* layout_26 = plugin_layout(fx, 26, 172);
        REQUIRE(layout_31 != nullptr);
        REQUIRE(layout_26 != nullptr);
        CHECK(layout_31 == layout_26);
        CHECK(params_size(*layout_31) == 26);
        REQUIRE(param_by_rtpc_id(*layout_31, 9));
        CHECK(param_by_rtpc_id(*layout_31, 9)->name == "ChannelLinkPercentage");

        auto make_block = [&](std::size_t size, std::uint8_t scope = 1) {
            std::vector<std::uint8_t> block(size);
            write_f32(block, 0, -12.0f);  // Threshold
            write_f32(block, 4, 4.0f);    // Ratio
            write_f32(block, 8, 0.25f);   // AttackTime
            write_f32(block, 12, 0.5f);   // ReleaseTime
            write_f32(block, 16, 2.0f);   // OutputGain
            write_f32(block, 20, 25.0f);  // ChannelLinkPercentage
            block[24] = 0;                // ProcessLFE
            block[25] = 1;                // ChannelLink
            if (size >= 27) {
                block[26] = scope;
            }
            return block;
        };

        auto check_values = [&](const std::vector<std::uint8_t>& block) {
            const auto values = decode_params(*layout_31, block);
            REQUIRE(values.has_value());
            REQUIRE(values->size() == 8);
            CHECK(values->at(0).param->name == "Threshold");
            CHECK(values->at(0).value == -12.0);
            CHECK(values->at(1).param->name == "Ratio");
            CHECK(values->at(1).value == 4.0);
            CHECK(values->at(2).param->name == "AttackTime");
            CHECK(values->at(2).value == 0.25);
            CHECK(values->at(3).param->name == "ReleaseTime");
            CHECK(values->at(3).value == 0.5);
            CHECK(values->at(4).param->name == "OutputGain");
            CHECK(values->at(4).value == 2.0);
            CHECK(values->at(5).param->name == "ChannelLinkPercentage");
            CHECK(values->at(5).param->rtpc_id == 9);
            CHECK(values->at(5).value == 25.0);
            CHECK(values->at(6).param->name == "ProcessLFE");
            CHECK(values->at(6).value == 0.0);
            CHECK(values->at(7).param->name == "ChannelLink");
            CHECK(values->at(7).value == 1.0);
        };

        check_values(make_block(26));
        check_values(make_block(31, 0));
        check_values(make_block(31, 1));

        auto with_sidechain = make_block(31, 1);
        with_sidechain[27] = 1;  // non-zero uSidechainId
        CHECK_FALSE(decode_params(*layout_31, with_sidechain));
        CHECK_FALSE(decode_params(*layout_31, make_block(31, 2)));
        CHECK_FALSE(decode_params(*layout_31, make_block(27)));
        CHECK_FALSE(decode_params(*layout_31, make_block(32)));

        const auto* legacy = plugin_layout(fx, 22, 154);
        REQUIRE(legacy != nullptr);
        CHECK(params_size(*legacy) == 22);
        std::vector<std::uint8_t> old_block(22);
        write_f32(old_block, 0, -18.0f);
        old_block[20] = 1;
        old_block[21] = 1;
        const auto old_vals = decode_params(*legacy, old_block);
        REQUIRE(old_vals.has_value());
        REQUIRE(old_vals->size() == 7);
        CHECK(old_vals->at(0).value == -18.0);
    }
}

TEST_CASE("BlockValue, versioned plugin layouts, big-endian decode, and Matrix Reverb round-trip") {
    // Version-aware layout dispatch (v135 vs v150).
    constexpr std::int64_t kMeterFx = (129 << 16) | kPluginEffect;
    constexpr std::int64_t kConvFx = (127 << 16) | kPluginEffect;
    constexpr std::int64_t kFutzFx = (110 << 16) | (256 << 4) | kPluginEffect;
    const auto* meter_135 = plugin_layout(kMeterFx, 0, 135);
    const auto* meter_144 = plugin_layout(kMeterFx, 0, 144);
    const auto* meter_150 = plugin_layout(kMeterFx, 0, 150);
    const auto* meter_exact_28_in_140 = plugin_layout(kMeterFx, 28, 140);
    REQUIRE(meter_135 != nullptr);
    REQUIRE(meter_144 != nullptr);
    REQUIRE(meter_150 != nullptr);
    REQUIRE(meter_exact_28_in_140 != nullptr);
    CHECK(params_size(*meter_135) == 27);
    CHECK(params_size(*meter_144) == 28);
    CHECK(params_size(*meter_150) == 28);
    CHECK(params_size(*meter_exact_28_in_140) == 28);

    const auto* conv_135 = plugin_layout(kConvFx, 0, 135);
    const auto* conv_145 = plugin_layout(kConvFx, 0, 145);
    const auto* conv_150 = plugin_layout(kConvFx, 0, 150);
    REQUIRE(conv_135 != nullptr);
    REQUIRE(conv_145 != nullptr);
    REQUIRE(conv_150 != nullptr);
    CHECK(conv_135->trailer.empty());
    CHECK(conv_145->trailer.size() == 1);
    CHECK(conv_150->trailer.size() == 1);

    const auto* futz_135 = plugin_layout(kFutzFx, 0, 135);
    const auto* futz_145 = plugin_layout(kFutzFx, 0, 145);
    const auto* futz_150 = plugin_layout(kFutzFx, 0, 150);
    REQUIRE(futz_135 != nullptr);
    REQUIRE(futz_145 != nullptr);
    REQUIRE(futz_150 != nullptr);
    CHECK(params_size(*futz_145) == params_size(*futz_135));
    CHECK(params_size(*futz_150) > params_size(*futz_145));

    // Big-endian Gain plugin block.
    constexpr std::int64_t kGainFx = (139 << 16) | kPluginEffect;
    const auto* gain = plugin_layout(kGainFx, 8, 135);
    REQUIRE(gain != nullptr);
    auto push_word = [](std::vector<std::uint8_t>& out, std::uint32_t v, bool be) {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(v >> (be ? (3 - i) * 8 : i * 8)));
        }
    };
    std::vector<std::uint8_t> gain_be;
    push_word(gain_be, std::bit_cast<std::uint32_t>(-6.0f), true);
    push_word(gain_be, std::bit_cast<std::uint32_t>(3.0f), true);
    const auto gain_vals = decode_params(*gain, gain_be, true);
    REQUIRE(gain_vals.has_value());
    REQUIRE(gain_vals->size() == 2);
    CHECK((*gain_vals)[0].value == -6.0);
    CHECK((*gain_vals)[1].value == 3.0);

    // Matrix Reverb resize (default -> custom 12 delays -> default) in both endiannesses.
    constexpr std::int64_t kMatrixFx = (115 << 16) | kPluginEffect;
    const auto* matrix = plugin_layout(kMatrixFx, 0, 135);
    REQUIRE(matrix != nullptr);
    for (const bool be : {false, true}) {
        std::vector<std::uint8_t> block;
        push_word(block, std::bit_cast<std::uint32_t>(4.0f), be);    // ReverbTime
        push_word(block, std::bit_cast<std::uint32_t>(2.0f), be);    // HFRatio
        push_word(block, 8u, be);                                    // NumberOfDelays
        push_word(block, std::bit_cast<std::uint32_t>(-96.3f), be);  // DryLevel
        push_word(block, std::bit_cast<std::uint32_t>(-35.0f), be);  // WetLevel
        push_word(block, std::bit_cast<std::uint32_t>(0.0f), be);    // PreDelay
        block.push_back(1);                                          // ProcessLFE
        push_word(block, 0u, be);                                    // DelayLengthsMode = Default
        REQUIRE(block.size() == params_size(*matrix));

        const auto custom = resize_matrix_reverb(*matrix, block, "DelayLengthsMode", 1, be);
        REQUIRE(custom.has_value());
        CHECK(custom->size() == params_size(*matrix) + 8 * sizeof(float));

        const auto grown = resize_matrix_reverb(*matrix, *custom, "NumberOfDelays", 12, be);
        REQUIRE(grown.has_value());
        CHECK(grown->size() == params_size(*matrix) + 12 * sizeof(float));

        const auto back = resize_matrix_reverb(*matrix, *grown, "DelayLengthsMode", 0, be);
        REQUIRE(back.has_value());
        CHECK(back->size() == params_size(*matrix));
    }

    // BlockValue: U32 0xFFFFFFFF stays 4294967295 (not -1), big-endian works, and SIZE_MAX offset throws.
    const std::vector<std::uint8_t> gap_bytes{0xFF, 0xFF, 0xFF, 0xFF, 0x12, 0x34, 0x56, 0x78};
    wwiser::Root root(std::make_unique<wwiser::Reader>(gap_bytes), "Test.bnk", "");
    wwiser::Field& gap = root.node("Test").gap("Gap", static_cast<std::int64_t>(gap_bytes.size()));
    const BlockValue u32_max{0, wwiser::FieldType::U32, "Max"};
    const auto value = read_block_value(gap, u32_max);
    REQUIRE(std::holds_alternative<std::int64_t>(value));
    CHECK(std::get<std::int64_t>(value) == std::int64_t{0xFFFFFFFF});
    const BlockValue overflow{std::numeric_limits<std::size_t>::max() - 1, wwiser::FieldType::U32, "Overflow"};
    CHECK_THROWS_AS(read_block_value(gap, overflow), wwiser::Error);
    const auto patched = with_block_value(gap, {4, wwiser::FieldType::U32, "Next"}, std::int64_t{42});
    REQUIRE(patched.size() == gap_bytes.size());
    gap.set_bytes(patched);
    CHECK(std::get<std::int64_t>(read_block_value(gap, {4, wwiser::FieldType::U32, "Next"})) == 42);

    const std::vector<std::uint8_t> be_bytes{0x12, 0x34, 0x56, 0x78};
    auto be_reader = std::make_unique<wwiser::Reader>(be_bytes);
    be_reader->set_big_endian(true);
    wwiser::Root be_root(std::move(be_reader), "TestBE.bnk", "");
    wwiser::Field& be_gap = be_root.node("Test").gap("Gap", static_cast<std::int64_t>(be_bytes.size()));
    const auto be_value = read_block_value(be_gap, {0, wwiser::FieldType::U32, "BE"});
    REQUIRE(std::holds_alternative<std::int64_t>(be_value));
    CHECK(std::get<std::int64_t>(be_value) == std::int64_t{0x12345678});
}

TEST_CASE("write_keeping_layout rejects size fields and structural counts without mutating state") {
    TempDir dir("wq_layout_guard_test");
    const auto bank_path = dir.path / "Guard.bnk";
    write_raw(bank_path, switch_and_random_bank(1234, 0));

    Workspace workspace;
    const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, true}};
    workspace.add(load_inputs(inputs, {}, {}));
    const auto& root = *workspace.banks()[0].root;
    REQUIRE(root.reader().disk().has_value());

    // Size field inside HIRC object.
    const auto* sound = hirc_object(root, 4001);
    REQUIRE(sound != nullptr);
    const auto* section_size = wwiser::direct_field(*sound, "dwSectionSize");
    REQUIRE(section_size != nullptr);
    const auto orig_section = section_size->int_value();
    CHECK_THROWS_AS(workspace.set_field(*section_size, orig_section - 4), LayoutChangedError);
    CHECK(section_size->int_value() == orig_section);
    CHECK(workspace.changes().empty());
    // Setting to the same value is a no-op.
    CHECK_NOTHROW(workspace.set_field(*section_size, orig_section));
    CHECK(workspace.changes().empty());

    // Size field on a chunk outside HIRC.
    const auto* hirc = wwiser::find_object(root, "HircChunk");
    REQUIRE(hirc != nullptr);
    const auto* chunk_size = wwiser::direct_field(*hirc, "dwChunkSize");
    REQUIRE(chunk_size != nullptr);
    const auto orig_chunk = chunk_size->int_value();
    CHECK_THROWS_AS(workspace.set_field(*chunk_size, orig_chunk + 4), LayoutChangedError);
    CHECK(chunk_size->int_value() == orig_chunk);
    CHECK(workspace.changes().empty());

    // Structural count inside HIRC object (Random container playlist count).
    const auto* random = hirc_object(root, 3001);
    REQUIRE(random != nullptr);
    const auto* playlist_count = wwiser::find_field(*random, "ulPlayListItem");
    REQUIRE(playlist_count != nullptr);
    const auto orig_playlist = playlist_count->int_value();
    CHECK_THROWS_AS(workspace.set_field(*playlist_count, orig_playlist - 1), LayoutChangedError);
    CHECK(playlist_count->int_value() == orig_playlist);
    CHECK(workspace.changes().empty());

    // Structural count outside HIRC (NumReleasableHircItem) — also verifies non-HIRC disk-backed check keeps disk().
    const auto* hirc_count = wwiser::direct_field(*hirc, "NumReleasableHircItem");
    REQUIRE(hirc_count != nullptr);
    const auto orig_hirc_count = hirc_count->int_value();
    CHECK_THROWS_AS(workspace.set_field(*hirc_count, orig_hirc_count - 1), LayoutChangedError);
    CHECK(hirc_count->int_value() == orig_hirc_count);
    CHECK(workspace.changes().empty());
    CHECK(workspace.banks()[0].root->reader().disk().has_value());

    // Valid non-HIRC field edit (e.g. dwSoundBankID) succeeds and keeps disk-backed DATA on disk.
    const auto* bank_id = wwiser::find_field(root, "dwSoundBankID");
    REQUIRE(bank_id != nullptr);
    workspace.set_field(*bank_id, std::int64_t{5678});
    CHECK(workspace.banks()[0].root->reader().disk().has_value());
    CHECK(workspace.changes().size() == 1);
    CHECK(wwiser::find_field(*workspace.banks()[0].root, "dwSoundBankID")->int_value() == 5678);
}

TEST_CASE("Workspace::remove_property writes an info log entry") {
    std::vector<std::string> logs;
    Workspace workspace([&](wwiser::LogLevel, std::string_view message) { logs.emplace_back(message); });
    LoadBatch batch;
    batch.banks.push_back(
        {{"Props.bnk", ".", FileKind::Bank}, wwiser::parse_bank(switch_and_random_bank(1234, 0), "Props.bnk")});
    workspace.add(std::move(batch));

    const auto* sound = hirc_object(*workspace.banks()[0].root, 4001);
    REQUIRE(sound != nullptr);
    workspace.add_property(*sound, "Volume", -6.0);
    logs.clear();
    workspace.remove_property(*hirc_object(*workspace.banks()[0].root, 4001), "Volume");
    REQUIRE_FALSE(logs.empty());
    CHECK(logs.back().find("Volume") != std::string::npos);
    CHECK(logs.back().find("removed") != std::string::npos);
}

TEST_CASE("Variant operations, weight validation, and playlist order restoration") {
    Workspace workspace;
    LoadBatch batch;
    batch.banks.push_back(
        {{"Variants.bnk", ".", FileKind::Bank}, wwiser::parse_bank(switch_and_random_bank(1234, 0), "Variants.bnk")});
    workspace.add(std::move(batch));

    const auto& root0 = *workspace.banks()[0].root;
    const auto* cntr = hirc_object(root0, 3001);
    const auto* s1 = hirc_object(root0, 4001);
    REQUIRE(cntr);
    REQUIRE(s1);
    const auto weights = playlist_weights(*cntr);
    REQUIRE(weights.size() == 2);
    CHECK_THROWS_AS(weight_value(*weights[0].field, std::numeric_limits<double>::quiet_NaN()), wwiser::Error);
    CHECK_THROWS_AS(weight_value(*weights[0].field, std::numeric_limits<double>::infinity()), wwiser::Error);
    CHECK_THROWS_AS(weight_value(*weights[0].field, 0.0), wwiser::Error);
    CHECK_THROWS_AS(weight_value(*weights[0].field, 101.0), wwiser::Error);
    CHECK(std::get<std::int64_t>(weight_value(*weights[0].field, 25.0)) == 25000);

    // Setting unequal weights enables _bIsUsingWeight bit.
    workspace.set_weight(*cntr, 4001, 25.0);
    CHECK(weight_flag_edit(*hirc_object(*workspace.banks()[0].root, 3001)) == std::nullopt);

    // Add variant to Random container, remove original with drop_references, undo/redo.
    const auto added_id =
        workspace.add_variant(*hirc_object(*workspace.banks()[0].root, 3001),
                              *hirc_object(*workspace.banks()[0].root, 4001), {'R', 'I', 'F', 'F'}, "extra.wem", {});
    REQUIRE(added_id != 0);
    CHECK(hirc_object(*workspace.banks()[0].root, added_id) != nullptr);
    workspace.remove_variant(*hirc_object(*workspace.banks()[0].root, 3001),
                             *hirc_object(*workspace.banks()[0].root, 4001), true);
    CHECK(hirc_object(*workspace.banks()[0].root, 4001) == nullptr);
    REQUIRE(workspace.undo());
    CHECK(hirc_object(*workspace.banks()[0].root, 4001) != nullptr);
    REQUIRE(workspace.redo());
    CHECK(hirc_object(*workspace.banks()[0].root, 4001) == nullptr);

    // Last-child removal is rejected.
    CHECK_THROWS_AS(without_variant(*workspace.banks()[0].root, 3003, 4004, false), wwiser::Error);

    // Moving a switch child and moving between containers.
    const auto switch_moved = with_switch_moved(*workspace.banks()[0].root, 3002, 4003, 111, 222);
    const auto groups = switch_groups(*hirc_object(*switch_moved, 3002));
    REQUIRE(groups.size() == 2);
    CHECK(std::ranges::find(groups[0].nodes, 4003) == groups[0].nodes.end());
    CHECK(std::ranges::find(groups[1].nodes, 4003) != groups[1].nodes.end());

    // Add a variant to Switch container under switch 222.
    Workspace::VariantOptions sw_opts;
    sw_opts.switch_id = 222;
    const auto sw_added =
        workspace.add_variant(*hirc_object(*workspace.banks()[0].root, 3002),
                              *hirc_object(*workspace.banks()[0].root, 4003), {'W', 'A', 'V', 'E'}, "sw.wem", sw_opts);
    const auto sw_groups = switch_groups(*hirc_object(*workspace.banks()[0].root, 3002));
    CHECK(std::ranges::find(sw_groups[1].nodes, sw_added) != sw_groups[1].nodes.end());

    // child_place / with_child_moved / with_child_at roundtrip preserves playlist position.
    const auto orig_place = child_place(*workspace.banks()[0].root, 3001, 4002);
    REQUIRE(orig_place.has_value());
    const auto moved_out = with_child_moved(*workspace.banks()[0].root, 3001, 3003, 4002, std::nullopt);
    CHECK(child_place(*moved_out, 3001, 4002) == std::nullopt);
    const auto moved_back = with_child_moved(*moved_out, 3003, 3001, 4002, std::nullopt);
    const auto restored = with_child_at(*moved_back, 3001, 4002, *orig_place);
    CHECK(child_place(*restored, 3001, 4002)->item == orig_place->item);
}

TEST_CASE("load_sharing_banks scans neighbor folders and filters false positives") {
    TempDir dir("wq_sharing_banks_test");
    const auto open_dir = dir.path / "sub";
    const auto open_bank = open_dir / "open.bnk";
    const auto same_dir_match = open_dir / "neighbor.bnk";
    const auto parent_match = dir.path / "parent_neighbor.bnk";
    const auto data_only_false = open_dir / "data_only.bnk";

    // Build a minimal bank referencing media ID 0x11223344 in HIRC.
    const auto make_ref_bank = [](std::uint32_t bank_id, std::uint32_t sound_id, std::uint32_t media_id) {
        BankBuilder hirc;
        hirc.u32(1);
        BankBuilder body;
        body.u32(sound_id).u32(0x00040001).u8(2).u32(media_id).u32(16).u8(0);
        body.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
        body.u8(0).u8(0).u8(0).u8(0).u32(0).u8(0).u8(0).u16(0).u8(0).u8(0).u8(0).u8(0).u16(0);
        hirc.u8(0x02).u32(static_cast<std::uint32_t>(body.data().size()));
        append_bytes(hirc, body.data());
        BankBuilder bkhd;
        bkhd.u32(135).u32(bank_id).u32(0).u32(0).u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);
        return bank.data();
    };
    constexpr std::uint32_t kTarget = 0x11223344u;
    write_raw(open_bank, make_ref_bank(1, 1001, kTarget));
    write_raw(same_dir_match, make_ref_bank(2, 1002, kTarget));
    write_raw(parent_match, make_ref_bank(3, 1003, kTarget));

    // A bank that contains kTarget bytes ONLY inside DATA (not in HIRC or DIDX).
    {
        BankBuilder hirc;
        hirc.u32(1);
        BankBuilder body;
        body.u32(1004).u32(0x00040001).u8(0).u32(9999).u32(16).u8(0);
        body.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
        body.u8(0).u8(0).u8(0).u8(0).u32(0).u8(0).u8(0).u16(0).u8(0).u8(0).u8(0).u8(0).u16(0);
        hirc.u8(0x02).u32(static_cast<std::uint32_t>(body.data().size()));
        append_bytes(hirc, body.data());
        BankBuilder didx;
        didx.u32(9999).u32(0).u32(16);
        BankBuilder data_chunk;
        data_chunk.u32(kTarget).u32(0).u32(0).u32(0);
        BankBuilder bkhd;
        bkhd.u32(135).u32(4).u32(0).u32(0).u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("DIDX", didx).chunk("DATA", data_chunk).chunk("HIRC", hirc);
        write_raw(data_only_false, bank.data());
    }

    // False positive: kTarget appears as unrelated HIRC field bytes (ulID), not media ref or DIDX.
    const auto hirc_false = open_dir / "hirc_false.bnk";
    write_raw(hirc_false, make_ref_bank(5, kTarget, 8888));

    Workspace workspace;
    const InputFile inputs[] = {{open_bank, dir.path, FileKind::Bank, true}};
    workspace.add(load_inputs(inputs, {}, {}));
    const std::int64_t ids[] = {static_cast<std::int64_t>(kTarget)};
    const auto loaded = load_sharing_banks(workspace, ids, {});
    REQUIRE(loaded.banks.size() == 2);
    std::vector<std::string> names;
    for (const auto& b : loaded.banks) {
        names.push_back(b.root->filename());
    }
    std::ranges::sort(names);
    CHECK(names == std::vector<std::string>{"neighbor.bnk", "parent_neighbor.bnk"});

    // Cancellation stops before returning results.
    std::stop_source stop;
    stop.request_stop();
    CHECK(load_sharing_banks(workspace, ids, {}, stop.get_token()).banks.empty());
}

TEST_CASE("bank headers follow SaveOptions::bank_header for loose banks, packages, and projects") {
    const auto make_key = [](std::uint8_t seed) {
        std::vector<std::uint8_t> key(24, 0);
        for (std::size_t i = 8; i < key.size(); ++i) {
            key[i] = static_cast<std::uint8_t>(seed + i * 7);
        }
        return key;
    };
    const auto xored = [](std::vector<std::uint8_t> bytes, std::span<const std::uint8_t> key) {
        for (std::size_t i = 0; i < key.size() && i < bytes.size(); ++i) {
            bytes[i] ^= key[i];
        }
        return bytes;
    };
    const auto key = make_key(0xA5);
    const auto other = make_key(0x3C);
    const auto plain = switch_and_random_bank(1234, 393239870);
    const auto encrypted = xored(plain, key);

    SECTION("plain bank with xorpad encrypts by default and appears in saved_files") {
        TempDir dir("wq_xorpad_plain_test");
        const auto bank_path = dir.path / "Test.bnk";
        const auto out_dir = dir.path / "out";
        write_raw(bank_path, plain);

        Workspace ws;
        ws.set_xorpad(key);
        const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, true}};
        ws.add(load_inputs(inputs, {}, ws.bank_options()));
        CHECK_FALSE(ws.has_encrypted_bank());

        SaveOptions opts{.target = SaveTarget::ModFolder, .folder = out_dir};
        CHECK(ws.header_mode(opts) == HeaderMode::Encrypt);
        REQUIRE(ws.saved_files(opts).size() == 1);

        const auto report = ws.save(opts);
        CHECK(report.errors.empty());
        REQUIRE(report.written.size() == 1);
        CHECK(read_bytes(out_dir / "Test.bnk") == encrypted);

        const auto without_key = load_inputs(
            std::array{InputFile{out_dir / "Test.bnk", out_dir, FileKind::Bank, true}}, {},
            wwiser::ParseOptions{.search_xorpad = false});
        REQUIRE(without_key.failures.size() == 1);
        CHECK(without_key.failures.front().needs_xorpad);

        const auto with_key = load_inputs(
            std::array{InputFile{out_dir / "Test.bnk", out_dir, FileKind::Bank, true}}, {},
            wwiser::ParseOptions{.xorpad = key, .search_xorpad = false});
        REQUIRE(with_key.banks.size() == 1);
        CHECK(with_key.banks.front().root->error_count() == 0);
    }

    SECTION("encrypted bank keeps original bytes for Keep/Encrypt and decrypts for Plain") {
        TempDir dir("wq_xorpad_enc_test");
        const auto bank_path = dir.path / "Enc.bnk";
        const auto out_dir = dir.path / "out";
        write_raw(bank_path, encrypted);

        Workspace ws;
        ws.set_xorpad(key);
        const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, true}};
        ws.add(load_inputs(inputs, {}, ws.bank_options()));
        CHECK(ws.has_encrypted_bank());

        CHECK(ws.saved_files(SaveOptions{.folder = out_dir, .bank_header = HeaderMode::Keep}).empty());
        CHECK(ws.saved_files(SaveOptions{.folder = out_dir, .bank_header = HeaderMode::Encrypt}).empty());
        CHECK(ws.saved_files(SaveOptions{.folder = out_dir, .bank_header = HeaderMode::Plain}).size() == 1);

        const auto plain_report = ws.save(SaveOptions{.folder = out_dir, .bank_header = HeaderMode::Plain});
        CHECK(plain_report.errors.empty());
        CHECK(read_bytes(out_dir / "Enc.bnk") == plain);
        const auto parsed_plain = wwiser::parse_bank_file(out_dir / "Enc.bnk", {.search_xorpad = false});
        CHECK(parsed_plain->error_count() == 0);

        // Re-encrypt with a different key.
        ws.set_xorpad(other);
        const SaveOptions rekey_opts{.folder = dir.path / "rekey", .bank_header = HeaderMode::Encrypt};
        CHECK(ws.saved_files(rekey_opts).size() == 1);
        const auto rekey_report = ws.save(rekey_opts);
        CHECK(rekey_report.errors.empty());
        CHECK(read_bytes(dir.path / "rekey" / "Enc.bnk") == xored(plain, other));
    }

    SECTION("Encrypt without key fails and recovered key emits a warning") {
        TempDir dir("wq_xorpad_errors_test");
        const auto bank_path = dir.path / "Plain.bnk";
        const auto out_dir = dir.path / "out";
        write_raw(bank_path, plain);

        std::vector<std::pair<wwiser::LogLevel, std::string>> logs;
        Workspace ws([&](wwiser::LogLevel level, std::string_view msg) { logs.emplace_back(level, msg); });
        ws.set_xorpad(std::vector<std::uint8_t>{}, true);  // empty key never marks recovered
        CHECK_FALSE(ws.has_xorpad());
        CHECK_FALSE(ws.xorpad_recovered());

        const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, true}};
        ws.add(load_inputs(inputs, {}, {}));

        const auto fail_report = ws.save(SaveOptions{.folder = out_dir, .bank_header = HeaderMode::Encrypt});
        CHECK_FALSE(fail_report.errors.empty());
        CHECK(fail_report.written.empty());
        CHECK_FALSE(fs::exists(out_dir / "Plain.bnk"));

        ws.set_xorpad(key, true);
        CHECK(ws.xorpad_recovered());
        logs.clear();
        const auto warn_report = ws.save(SaveOptions{.folder = out_dir, .bank_header = HeaderMode::Encrypt});
        CHECK(warn_report.errors.empty());
        const bool warned = std::ranges::any_of(logs, [](const auto& entry) {
            return entry.first == wwiser::LogLevel::Warning && entry.second.find("recovered key") != std::string::npos;
        });
        CHECK(warned);
    }

    SECTION("package copy encrypts repeatedly in ModFolder, keeps plain on Keep, and updates written_key InPlace") {
        TempDir dir("wq_xorpad_pck_test");
        const auto bank_path = dir.path / "Test.bnk";
        const auto pck_path = dir.path / "Test.pck";
        write_raw(bank_path, plain);
        write_raw(pck_path, localized_package(plain, 1234));

        Workspace ws;
        ws.set_xorpad(key);
        const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, true},
                                    {pck_path, dir.path, FileKind::Package, true}};
        ws.add(load_inputs(inputs, {}, ws.bank_options()));

        const auto read_pck_bank = [](const fs::path& file) {
            const auto pkg = wwiser::Package::open(file);
            const auto* entry = pkg.find(wwiser::PackageTable::Banks, 1234, 1);
            REQUIRE(entry != nullptr);
            return pkg.bytes(*entry);
        };

        const auto out1 = dir.path / "out1";
        const auto out2 = dir.path / "out2";
        const auto out_keep = dir.path / "out_keep";
        const SaveOptions enc1{.folder = out1, .bank_header = HeaderMode::Encrypt};
        const SaveOptions enc2{.folder = out2, .bank_header = HeaderMode::Encrypt};
        REQUIRE(ws.saved_files(enc1).size() == 2);
        CHECK(ws.save(enc1).errors.empty());
        CHECK(read_bytes(out1 / "Test.bnk") == encrypted);
        CHECK(read_pck_bank(out1 / "Test.pck") == encrypted);

        // Second ModFolder Encrypt export must still rewrite both bank and package encrypted.
        REQUIRE(ws.saved_files(enc2).size() == 2);
        CHECK(ws.save(enc2).errors.empty());
        CHECK(read_bytes(out2 / "Test.bnk") == encrypted);
        CHECK(read_pck_bank(out2 / "Test.pck") == encrypted);

        // In-place Keep after ModFolder Encrypt writes nothing.
        CHECK(ws.saved_files(SaveOptions{.folder = out_keep, .bank_header = HeaderMode::Keep}).empty());

        // In-place Encrypt updates written_key for both loose bank and package copy.
        const SaveOptions inplace_enc{.target = SaveTarget::InPlace, .bank_header = HeaderMode::Encrypt};
        REQUIRE(ws.saved_files(inplace_enc).size() == 2);
        CHECK(ws.save(inplace_enc).errors.empty());
        CHECK(read_bytes(bank_path) == encrypted);
        CHECK(read_pck_bank(pck_path) == encrypted);
        CHECK(ws.saved_files(inplace_enc).empty());
        CHECK(ws.saved_files(SaveOptions{.target = SaveTarget::InPlace, .bank_header = HeaderMode::Keep}).empty());
        CHECK(ws.saved_files(SaveOptions{.target = SaveTarget::InPlace, .bank_header = HeaderMode::Plain}).size() == 2);

        // Regression #17: InPlace + Keep with a non-empty packed.written_key must not read freed memory.
        const auto* sound = hirc_object(*ws.banks()[0].root, 4001);
        REQUIRE(sound != nullptr);
        ws.set_field(*wwiser::find_field(*sound, "DirectParentID"), std::int64_t{3003});
        const SaveOptions inplace_keep{.target = SaveTarget::InPlace, .bank_header = HeaderMode::Keep};
        REQUIRE(ws.saved_files(inplace_keep).size() == 2);
        const auto keep_report = ws.save(inplace_keep);
        CHECK(keep_report.errors.empty());
        REQUIRE(keep_report.written.size() == 2);
        CHECK(ws.saved_files(inplace_enc).empty());
        CHECK(ws.saved_files(SaveOptions{.target = SaveTarget::InPlace, .bank_header = HeaderMode::Plain}).size() == 2);
        const auto reloaded_bank = wwiser::parse_bank_file(bank_path, {.xorpad = key, .search_xorpad = false});
        CHECK(reloaded_bank->error_count() == 0);
        const auto reloaded_pkg = wwiser::Package::open(pck_path);
        const auto* reloaded_entry = reloaded_pkg.find(wwiser::PackageTable::Banks, 1234, 1);
        REQUIRE(reloaded_entry != nullptr);
        CHECK(reloaded_pkg.bytes(*reloaded_entry) == read_bytes(bank_path));
    }

    SECTION("wqmod round-trips bank_header and xorpad_recovered") {
        TempDir dir("wq_xorpad_project_test");
        const auto bank_path = dir.path / "Test.bnk";
        write_raw(bank_path, plain);

        Workspace ws;
        ws.set_xorpad(key, true);
        const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, true}};
        ws.add(load_inputs(inputs, {}, ws.bank_options()));

        std::vector<fs::path> missing;
        const auto save_and_read = [&](std::optional<HeaderMode> mode, const char* name) {
            const auto file = dir.path / name;
            ProjectSource src;
            src.game_folder = dir.path;
            src.export_options.bank_header = mode;
            save_mod_project(ws, src, file, missing);
            const ZipReader reader(file);
            return read_mod_project(reader, file);
        };

        const auto p_plain = save_and_read(HeaderMode::Plain, "plain.wqmod");
        CHECK(p_plain.bank_header == HeaderMode::Plain);
        CHECK(p_plain.xorpad == key);
        CHECK(p_plain.xorpad_recovered);
        CHECK(export_options(p_plain).bank_header == HeaderMode::Plain);

        const auto p_keep = save_and_read(HeaderMode::Keep, "keep.wqmod");
        CHECK(p_keep.bank_header == HeaderMode::Keep);

        const auto p_default = save_and_read(std::nullopt, "default.wqmod");
        CHECK_FALSE(p_default.bank_header.has_value());
        CHECK(p_default.xorpad_recovered);
    }
}

namespace {

std::vector<std::uint8_t> make_pcm_wem(std::uint32_t ms, std::uint8_t fill = 0x11) {
    constexpr std::uint32_t kRate = 48000;
    const std::uint32_t samples = kRate * ms / 1000;
    const std::uint32_t data_size = samples * 2;
    BankBuilder wem;
    wem.tag("RIFF").u32(4 + 8 + 16 + 8 + data_size).tag("WAVE");
    wem.tag("fmt ").u32(16).u16(0x0001).u16(1).u32(kRate).u32(kRate * 2).u16(2).u16(16);
    wem.tag("data").u32(data_size);
    for (std::uint32_t i = 0; i < data_size; ++i) {
        wem.u8(fill);
    }
    return wem.data();
}

std::vector<std::uint8_t> make_vorbis_wem(std::uint32_t ms, std::uint8_t fill = 0x22) {
    constexpr std::uint32_t kRate = 48000;
    constexpr std::uint32_t kFmtSize = 0x42;
    const std::uint32_t samples = kRate * ms / 1000;
    const std::uint32_t data_size = 64;
    BankBuilder fmt;
    fmt.u16(0xFFFF).u16(1).u32(kRate).u32(12000).u16(0).u16(0).u16(0x30).zeros(6).u32(samples).zeros(kFmtSize - 0x1C);
    BankBuilder wem;
    wem.tag("RIFF").u32(4 + 8 + kFmtSize + 8 + data_size).tag("WAVE");
    wem.tag("fmt ");
    wem.u32(kFmtSize);
    append_bytes(wem, fmt.data());
    wem.tag("data").u32(data_size);
    for (std::uint32_t i = 0; i < data_size; ++i) {
        wem.u8(fill);
    }
    return wem.data();
}

std::vector<std::uint8_t> single_sound_bank(std::uint32_t bank_id, std::uint32_t sound_id, std::uint32_t media_id,
                                            wwiser::MediaStorage storage, std::uint32_t plugin_id,
                                            std::span<const std::uint8_t> embedded_wem, std::uint32_t media_size = 0) {
    const std::uint32_t reported_size =
        media_size != 0 ? media_size : static_cast<std::uint32_t>(embedded_wem.size());
    BankBuilder sound;
    sound.u32(sound_id)
        .u32(plugin_id)
        .u8(static_cast<std::uint8_t>(wwiser::stream_type(135, storage)))
        .u32(media_id)
        .u32(reported_size)
        .u8(0);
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
    bkhd.u32(135).u32(bank_id).u32(0).u32(0).u32(0);

    BankBuilder bank;
    bank.chunk("BKHD", bkhd);
    if (!embedded_wem.empty()) {
        BankBuilder didx;
        didx.u32(media_id).u32(0).u32(static_cast<std::uint32_t>(embedded_wem.size()));
        BankBuilder data_chunk;
        append_bytes(data_chunk, embedded_wem);
        bank.chunk("DIDX", didx).chunk("DATA", data_chunk);
    }
    bank.chunk("HIRC", hirc);
    return bank.data();
}

std::vector<std::uint8_t> bank_with_extra_sound(std::uint32_t bank_id, std::uint32_t extra_sound_id,
                                                std::uint32_t extra_media_id, std::span<const std::uint8_t> extra_wem) {
    auto sound_body = [](std::uint32_t id, std::uint32_t media_id, std::uint32_t parent_id, std::uint32_t size) {
        BankBuilder data;
        data.u32(id).u32(0x00010001).u8(0).u32(media_id).u32(size).u8(0);
        data.u8(0).u8(0).u8(0).u32(0).u32(parent_id).u8(0);
        data.u8(0).u8(0);
        data.u8(0);
        data.u8(0).u32(0);
        data.u8(0).u8(0).u16(0).u8(0).u8(0);
        data.u8(0).u8(0);
        data.u16(0);
        return data;
    };
    auto base_params = [](std::uint32_t id) {
        BankBuilder data;
        data.u32(id);
        data.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
        data.u8(0).u8(0);
        data.u8(0);
        data.u8(0).u32(0);
        data.u8(0).u8(0).u16(0).u8(0).u8(0);
        data.u8(0).u8(0);
        data.u16(0);
        return data;
    };
    auto add_obj = [](BankBuilder& hirc, std::uint8_t type, const BankBuilder& body) {
        hirc.u8(type).u32(static_cast<std::uint32_t>(body.data().size()));
        append_bytes(hirc, body.data());
    };
    auto add_random = [&](BankBuilder& hirc, std::uint32_t id, const std::vector<std::uint32_t>& children) {
        auto body = base_params(id);
        body.u16(0).u16(0).u16(0);
        append_f32(body, 0.0f);
        append_f32(body, 0.0f);
        append_f32(body, 0.0f);
        body.u16(0).u8(0).u8(0).u8(0).u8(0);
        body.u32(static_cast<std::uint32_t>(children.size()));
        for (const auto child : children) {
            body.u32(child);
        }
        body.u16(static_cast<std::uint16_t>(children.size()));
        for (const auto child : children) {
            body.u32(child).u32(50000);
        }
        add_obj(hirc, 0x05, body);
    };

    const auto base_wem = make_pcm_wem(20, 0x10);
    BankBuilder didx;
    BankBuilder data_chunk;
    auto add_media = [&](std::uint32_t id, std::span<const std::uint8_t> bytes) {
        didx.u32(id).u32(static_cast<std::uint32_t>(data_chunk.data().size())).u32(static_cast<std::uint32_t>(bytes.size()));
        append_bytes(data_chunk, bytes);
    };
    add_media(5001, base_wem);
    if (!extra_wem.empty()) {
        add_media(extra_media_id, extra_wem);
    }

    BankBuilder hirc;
    hirc.u32(extra_wem.empty() ? 2u : 3u);
    add_obj(hirc, 0x02, sound_body(4001, 5001, 3001, static_cast<std::uint32_t>(base_wem.size())));
    add_random(hirc, 3001, {4001});
    if (!extra_wem.empty()) {
        add_obj(hirc, 0x02, sound_body(extra_sound_id, extra_media_id, 0, static_cast<std::uint32_t>(extra_wem.size())));
    }

    BankBuilder bkhd;
    bkhd.u32(135).u32(bank_id).u32(0).u32(0).u32(0);
    BankBuilder bank;
    bank.chunk("BKHD", bkhd).chunk("DIDX", didx).chunk("DATA", data_chunk).chunk("HIRC", hirc);
    return bank.data();
}

}  // namespace

TEST_CASE("Workspace::replace_media updates codec and music duration only for dependent sources") {
    const auto pcm_wem = make_pcm_wem(100, 0x11);
    const auto vorbis_wem = make_vorbis_wem(100, 0x22);

    SECTION("replacing one bank's embedded copy leaves an independent bank with the same media ID untouched") {
        TempDir dir("wq_codec_scope_embedded");
        const auto bank_a = dir.path / "a" / "TestA.bnk";
        const auto bank_b = dir.path / "b" / "TestB.bnk";
        const auto bytes_a = single_sound_bank(1001, 10001, 30001, wwiser::MediaStorage::Bank, 0x00010001, pcm_wem);
        const auto bytes_b = single_sound_bank(1002, 10002, 30001, wwiser::MediaStorage::Bank, 0x00010001, pcm_wem);
        write_raw(bank_a, bytes_a);
        write_raw(bank_b, bytes_b);

        Workspace ws;
        const InputFile inputs[] = {{bank_a, dir.path, FileKind::Bank, true},
                                    {bank_b, dir.path, FileKind::Bank, true}};
        ws.add(load_inputs(inputs, {}, {}));
        MediaReplacement rep;
        rep.id = 30001;
        rep.data = vorbis_wem;
        rep.copies = std::vector<MediaLocation>{{{FileKind::Bank, 0}, 30001, 0, pcm_wem.size(), false}};
        ws.replace_media(std::vector{std::move(rep)});

        const auto* plugin_a = wwiser::find_field(*hirc_object(*ws.banks()[0].root, 10001), "ulPluginID");
        const auto* plugin_b = wwiser::find_field(*hirc_object(*ws.banks()[1].root, 10002), "ulPluginID");
        REQUIRE(plugin_a != nullptr);
        REQUIRE(plugin_b != nullptr);
        CHECK(plugin_a->int_value() == 0x00040001);
        CHECK(plugin_b->int_value() == 0x00010001);
        CHECK(wwiser::write_bank(*ws.banks()[1].root) == bytes_b);
        const auto issues = ws.check();
        CHECK(std::ranges::none_of(issues, [](const Issue& i) { return i.kind == IssueKind::SourceCodecMismatch; }));
    }

    SECTION("replacing an external streamed WEM updates the streamed source but not an embedded copy") {
        TempDir dir("wq_codec_scope_streamed");
        const auto bank_s = dir.path / "Stream.bnk";
        const auto bank_e = dir.path / "Embed.bnk";
        const auto loose_wem = dir.path / "30001.wem";
        const auto bytes_s = single_sound_bank(2001, 20001, 30001, wwiser::MediaStorage::Streamed, 0x00010001, {},
                                               static_cast<std::uint32_t>(pcm_wem.size()));
        const auto bytes_e = single_sound_bank(2002, 20002, 30001, wwiser::MediaStorage::Bank, 0x00010001, pcm_wem);
        write_raw(bank_s, bytes_s);
        write_raw(bank_e, bytes_e);
        write_raw(loose_wem, pcm_wem);

        Workspace ws;
        const InputFile inputs[] = {{bank_s, dir.path, FileKind::Bank, true},
                                    {bank_e, dir.path, FileKind::Bank, true},
                                    {loose_wem, dir.path, FileKind::Media, true}};
        ws.add(load_inputs(inputs, {}, {}));
        MediaReplacement rep;
        rep.id = 30001;
        rep.data = vorbis_wem;
        rep.copies = std::vector<MediaLocation>{{{FileKind::Media, 0}, 30001, 0, pcm_wem.size(), false}};
        ws.replace_media(std::vector{std::move(rep)});

        const auto* plugin_s = wwiser::find_field(*hirc_object(*ws.banks()[0].root, 20001), "ulPluginID");
        const auto* plugin_e = wwiser::find_field(*hirc_object(*ws.banks()[1].root, 20002), "ulPluginID");
        REQUIRE(plugin_s != nullptr);
        REQUIRE(plugin_e != nullptr);
        CHECK(plugin_s->int_value() == 0x00040001);
        CHECK(plugin_e->int_value() == 0x00010001);
        CHECK(wwiser::write_bank(*ws.banks()[1].root) == bytes_e);
    }

    SECTION("replacing a music WEM in one copy of MusicBank leaves the other copy unchanged") {
        const auto fixture = fs::path(WQ_TEST_FIXTURES_DIR) / "wwise2019" / "game" / "MusicBank.bnk";
        if (fs::is_regular_file(fixture)) {
            TempDir dir("wq_music_scope");
            const auto bank_a = dir.path / "a" / "MusicBank.bnk";
            const auto bank_b = dir.path / "b" / "MusicBank.bnk";
            const auto original = read_bytes(fixture);
            write_raw(bank_a, original);
            write_raw(bank_b, original);

            Workspace ws;
            const InputFile inputs[] = {{bank_a, dir.path, FileKind::Bank, true},
                                        {bank_b, dir.path, FileKind::Bank, true}};
            ws.add(load_inputs(inputs, {}, {}));

            const auto find_duration = [](const wwiser::Root& root, std::int64_t media_id) -> std::optional<double> {
                for (const auto* obj : wwiser::hirc_items(root)) {
                    if (obj->name() != "CAkMusicTrack") {
                        continue;
                    }
                    for (const auto* node : wwiser::find_all(*obj, wwiser::NodeQuery::named("AkTrackSrcInfo"))) {
                        if (node->kind() != wwiser::NodeKind::Object) {
                            continue;
                        }
                        const auto* src = wwiser::direct_field(*node, "sourceID");
                        const auto* dur = wwiser::direct_field(*node, "fSrcDuration");
                        if (src && dur && src->int_value() == media_id) {
                            return wwiser::as_number(dur->value());
                        }
                    }
                }
                return std::nullopt;
            };
            const auto orig_dur = find_duration(*ws.banks()[0].root, 83564793);
            REQUIRE(orig_dur.has_value());
            const auto copies = ws.locate_media(83564793);
            const auto copy_a = std::ranges::find_if(copies, [](const MediaLocation& loc) {
                return loc.file == FileRef{FileKind::Bank, 0};
            });
            REQUIRE(copy_a != copies.end());

            MediaReplacement rep;
            rep.id = 83564793;
            rep.data = make_pcm_wem(100, 0x33);
            rep.copies = std::vector<MediaLocation>{*copy_a};
            ws.replace_media(std::vector{std::move(rep)});

            const auto dur_a = find_duration(*ws.banks()[0].root, 83564793);
            const auto dur_b = find_duration(*ws.banks()[1].root, 83564793);
            REQUIRE(dur_a.has_value());
            REQUIRE(dur_b.has_value());
            CHECK(std::abs(*dur_a - 100.0) < 0.01);
            CHECK(*dur_b == *orig_dur);
            CHECK(wwiser::write_bank(*ws.banks()[1].root) == original);
        }
    }
}

TEST_CASE("Workspace preserves BNK-PCK link after export and add, and restores package on close") {
    TempDir dir("wq_bnk_pck_link");
    const auto bank_path = dir.path / "Test.bnk";
    const auto pck_path = dir.path / "Test.pck";
    const auto other_path = dir.path / "Other.bnk";
    const auto bank_bytes = switch_and_random_bank(1234, 0);
    const auto other_bytes = switch_and_random_bank(5678, 0);
    write_raw(bank_path, bank_bytes);
    write_raw(pck_path, localized_package(bank_bytes, 1234));
    write_raw(other_path, other_bytes);

    Workspace ws;
    const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, true},
                                {pck_path, dir.path, FileKind::Package, true}};
    ws.add(load_inputs(inputs, {}, {}));
    REQUIRE(ws.bank_packages(0).size() == 1);

    const auto* sound = hirc_object(*ws.banks()[0].root, 4001);
    REQUIRE(sound != nullptr);
    ws.set_field(*wwiser::find_field(*sound, "DirectParentID"), std::int64_t{3003});

    const auto out1 = dir.path / "out1";
    const auto report1 = ws.save(SaveOptions{.folder = out1});
    CHECK(report1.errors.empty());
    CHECK(report1.written.size() == 2);
    REQUIRE(ws.bank_packages(0).size() == 1);

    // Adding an unrelated bank must keep the confirmed BNK-PCK link intact.
    const InputFile extra[] = {{other_path, dir.path, FileKind::Bank, true}};
    ws.add(load_inputs(extra, {}, {}));
    REQUIRE(ws.bank_packages(0).size() == 1);

    const auto* sound_again = hirc_object(*ws.banks()[0].root, 4001);
    REQUIRE(sound_again != nullptr);
    ws.set_field(*wwiser::find_field(*sound_again, "DirectParentID"), std::int64_t{3002});

    const auto out2 = dir.path / "out2";
    const auto report2 = ws.save(SaveOptions{.folder = out2});
    CHECK(report2.errors.empty());
    CHECK(report2.written.size() == 2);
    const auto saved_pck = wwiser::Package::open(out2 / "Test.pck");
    const auto* entry = saved_pck.find(wwiser::PackageTable::Banks, 1234, 1);
    REQUIRE(entry != nullptr);
    CHECK(saved_pck.bytes(*entry) == read_bytes(out2 / "Test.bnk"));

    // Undo the loose bank edits, close the loose bank, and confirm the package entry reverts to its original bytes.
    REQUIRE(ws.undo().has_value());
    REQUIRE(ws.undo().has_value());
    const FileRef closing[] = {{FileKind::Bank, 0}};
    REQUIRE(ws.can_close(closing));
    ws.close(closing);
    const auto* pkg_entry = ws.packages()[0].package->find(wwiser::PackageTable::Banks, 1234, 1);
    REQUIRE(pkg_entry != nullptr);
    CHECK(ws.packages()[0].package->bytes(*pkg_entry) == bank_bytes);
}

TEST_CASE("Workspace::save refuses colliding output paths without writing") {
    const auto edit_sound = [](Workspace& ws, std::size_t bank_idx, std::int64_t parent_id) {
        const auto* sound = hirc_object(*ws.banks()[bank_idx].root, 4001);
        REQUIRE(sound != nullptr);
        ws.set_field(*wwiser::find_field(*sound, "DirectParentID"), parent_id);
    };

    SECTION("individually opened banks with the same filename") {
        TempDir dir("wq_save_collision_files");
        const auto a = dir.path / "a" / "Test.bnk";
        const auto b = dir.path / "b" / "Test.bnk";
        const auto out = dir.path / "out";
        write_raw(a, switch_and_random_bank(1, 0));
        write_raw(b, switch_and_random_bank(2, 0));

        Workspace ws;
        const InputFile inputs[] = {{a, a.parent_path(), FileKind::Bank, false},
                                    {b, b.parent_path(), FileKind::Bank, false}};
        ws.add(load_inputs(inputs, {}, {}));
        edit_sound(ws, 0, 3003);
        edit_sound(ws, 1, 3002);

        const auto report = ws.save(SaveOptions{.folder = out});
        CHECK_FALSE(report.errors.empty());
        CHECK(report.written.empty());
        CHECK_FALSE(fs::exists(out / "Test.bnk"));
        CHECK(report.errors.front().find("Test.bnk") != std::string::npos);
        CHECK(report.errors.front().find(wwiser::path_to_utf8(a)) != std::string::npos);
        CHECK(report.errors.front().find(wwiser::path_to_utf8(b)) != std::string::npos);
    }

    SECTION("keep_structure disabled collides across language subfolders") {
        TempDir dir("wq_save_collision_flat");
        const auto ru = dir.path / "ru" / "Test.bnk";
        const auto en = dir.path / "en" / "Test.bnk";
        const auto out = dir.path / "out";
        write_raw(ru, switch_and_random_bank(1, 0));
        write_raw(en, switch_and_random_bank(2, 0));

        Workspace ws;
        const InputFile inputs[] = {{ru, dir.path, FileKind::Bank, true}, {en, dir.path, FileKind::Bank, true}};
        ws.add(load_inputs(inputs, {}, {}));
        edit_sound(ws, 0, 3003);
        edit_sound(ws, 1, 3002);

        const auto report = ws.save(SaveOptions{.folder = out, .keep_structure = false});
        CHECK_FALSE(report.errors.empty());
        CHECK(report.written.empty());
        CHECK_FALSE(fs::exists(out / "Test.bnk"));
    }

    SECTION("case-insensitive filename collision") {
        TempDir dir("wq_save_collision_case");
        const auto upper = dir.path / "a" / "Test.bnk";
        const auto lower = dir.path / "b" / "test.bnk";
        const auto out = dir.path / "out";
        write_raw(upper, switch_and_random_bank(1, 0));
        write_raw(lower, switch_and_random_bank(2, 0));

        Workspace ws;
        const InputFile inputs[] = {{upper, upper.parent_path(), FileKind::Bank, false},
                                    {lower, lower.parent_path(), FileKind::Bank, false}};
        ws.add(load_inputs(inputs, {}, {}));
        edit_sound(ws, 0, 3003);
        edit_sound(ws, 1, 3002);

        const auto report = ws.save(SaveOptions{.folder = out});
        CHECK_FALSE(report.errors.empty());
        CHECK(report.written.empty());
        CHECK_FALSE(fs::exists(out / "Test.bnk"));
    }

    SECTION("loose WEM files with the same filename") {
        TempDir dir("wq_save_collision_wem");
        const auto a = dir.path / "a" / "5001.wem";
        const auto b = dir.path / "b" / "5001.wem";
        const auto out = dir.path / "out";
        write_raw(a, make_pcm_wem(20, 0x11));
        write_raw(b, make_pcm_wem(20, 0x22));

        Workspace ws;
        const InputFile inputs[] = {{a, a.parent_path(), FileKind::Media, false},
                                    {b, b.parent_path(), FileKind::Media, false}};
        ws.add(load_inputs(inputs, {}, {}));
        const auto rep_wem = make_pcm_wem(40, 0x33);
        MediaReplacement r0{.id = 5001,
                            .data = rep_wem,
                            .copies = std::vector<MediaLocation>{{{FileKind::Media, 0}, 5001, 0, 0, false}}};
        MediaReplacement r1{.id = 5001,
                            .data = make_pcm_wem(40, 0x44),
                            .copies = std::vector<MediaLocation>{{{FileKind::Media, 1}, 5001, 0, 0, false}}};
        ws.replace_media(std::vector{std::move(r0), std::move(r1)});

        const auto report = ws.save(SaveOptions{.folder = out});
        CHECK_FALSE(report.errors.empty());
        CHECK(report.written.empty());
        CHECK_FALSE(fs::exists(out / "5001.wem"));
    }
}

TEST_CASE("apply_mod_project remaps media replacements when added variant media ID collides") {
    TempDir dir("wq_variant_media_remap");
    const auto wem_200 = make_pcm_wem(200, 0x22);
    const auto wem_300 = make_pcm_wem(300, 0x33);
    const auto wem_100 = make_pcm_wem(100, 0x11);
    const auto bank_v1 = dir.path / "v1" / "Test.bnk";
    const auto project_file = dir.path / "mod.wqmod";
    write_raw(bank_v1, bank_with_extra_sound(1234, 0, 0, {}));

    Workspace ws_create;
    const InputFile v1_inputs[] = {{bank_v1, bank_v1.parent_path(), FileKind::Bank, false}};
    ws_create.add(load_inputs(v1_inputs, {}, {}));
    const auto* container = hirc_object(*ws_create.banks()[0].root, 3001);
    const auto* like = hirc_object(*ws_create.banks()[0].root, 4001);
    REQUIRE(container != nullptr);
    REQUIRE(like != nullptr);
    const auto added_sound = ws_create.add_variant(*container, *like, wem_200, "variant.wem", {});
    REQUIRE(ws_create.changes().size() == 1);
    const auto added_media = ws_create.changes().front().media;
    REQUIRE(added_media > 0);
    ws_create.replace_media(added_media, wem_300, "variant_300.wem");
    REQUIRE(ws_create.changes().size() == 2);

    ProjectSource src;
    src.game_folder = bank_v1.parent_path();
    src.export_options.folder = dir.path / "unused_out";
    std::vector<fs::path> missing;
    save_mod_project(ws_create, src, project_file, missing);

    const ZipReader archive(project_file);
    auto project = read_mod_project(archive, project_file);
    REQUIRE(project.changes.size() == 2);

    SECTION("collision with an existing sound in the same bank") {
        const auto bank_v2 = dir.path / "v2" / "Test.bnk";
        write_raw(bank_v2, bank_with_extra_sound(1234, 4099, static_cast<std::uint32_t>(added_media), wem_100));
        project.game_folder = bank_v2.parent_path();

        Workspace ws_apply;
        const InputFile v2_inputs[] = {{bank_v2, bank_v2.parent_path(), FileKind::Bank, false}};
        ws_apply.add(load_inputs(v2_inputs, {}, {}));
        const auto results = apply_mod_project(ws_apply, project, archive, {});
        REQUIRE(results.size() == 2);
        CHECK(results[0].status == ApplyStatus::Warning);
        CHECK(results[0].reason == ApplyReason::IdChanged);
        CHECK(results[0].detail.find(".wem") != std::string::npos);
        CHECK(results[1].status == ApplyStatus::Applied);

        const auto out = dir.path / "out_same_bank";
        const auto saved = ws_apply.save(SaveOptions{.folder = out});
        CHECK(saved.errors.empty());

        Workspace ws_reopen;
        const InputFile reopened_inputs[] = {{out / "Test.bnk", out, FileKind::Bank, false}};
        ws_reopen.add(load_inputs(reopened_inputs, {}, {}));
        const auto old_copies = ws_reopen.locate_media(added_media);
        REQUIRE(old_copies.size() == 1);
        CHECK(ws_reopen.media_bytes(old_copies.front()) == wem_100);

        const auto new_sound_id = ws_apply.changes().front().object;
        const auto* new_sound = hirc_object(*ws_reopen.banks()[0].root, new_sound_id);
        REQUIRE(new_sound != nullptr);
        const auto* new_source = wwiser::find_field(*new_sound, "sourceID");
        REQUIRE(new_source != nullptr);
        const auto new_media_id = new_source->int_value();
        CHECK(new_media_id != added_media);
        const auto new_copies = ws_reopen.locate_media(new_media_id);
        REQUIRE(new_copies.size() == 1);
        CHECK(ws_reopen.media_bytes(new_copies.front()) == wem_300);
        // Existing sound's media ID must remain untouched.
        CHECK(added_sound > 0);
    }

    SECTION("collision with a loose WEM file in another file") {
        const auto bank_dir = dir.path / "cross";
        const auto bank_cross = bank_dir / "Test.bnk";
        const auto colliding_wem = bank_dir / std::format("{}.wem", added_media);
        write_raw(bank_cross, bank_with_extra_sound(1234, 0, 0, {}));
        write_raw(colliding_wem, wem_100);
        project.game_folder = bank_dir;

        Workspace ws_apply;
        const InputFile cross_inputs[] = {{bank_cross, bank_dir, FileKind::Bank, false},
                                          {colliding_wem, bank_dir, FileKind::Media, false}};
        ws_apply.add(load_inputs(cross_inputs, {}, {}));
        const auto results = apply_mod_project(ws_apply, project, archive, {});
        REQUIRE(results.size() == 2);
        CHECK(results[0].status == ApplyStatus::Warning);
        CHECK(results[0].reason == ApplyReason::IdChanged);
        CHECK(results[1].status == ApplyStatus::Applied);

        const auto loose_copies = ws_apply.locate_media(added_media);
        REQUIRE(loose_copies.size() == 1);
        CHECK(loose_copies.front().file.kind == FileKind::Media);
        CHECK(ws_apply.media_bytes(loose_copies.front()) == wem_100);

        const auto new_media_id = ws_apply.changes().front().media;
        CHECK(new_media_id != added_media);
        const auto bank_copies = ws_apply.locate_media(new_media_id);
        REQUIRE(bank_copies.size() == 1);
        CHECK(bank_copies.front().file.kind == FileKind::Bank);
        CHECK(ws_apply.media_bytes(bank_copies.front()) == wem_300);
    }
}

TEST_CASE("Manual override of auto-computed music duration survives wqmod round-trip") {
    const auto fixture = fs::path(WQ_TEST_FIXTURES_DIR) / "wwise2019" / "game" / "MusicBank.bnk";
    if (!fs::is_regular_file(fixture)) {
        SKIP("MusicBank.bnk fixture missing");
    }
    TempDir dir("wq_manual_music_duration");
    const auto bank_path = dir.path / "MusicBank.bnk";
    const auto project_file = dir.path / "music.wqmod";
    write_raw(bank_path, read_bytes(fixture));

    const auto find_duration_field = [](const wwiser::Root& root, std::int64_t media_id) -> const wwiser::Field* {
        for (const auto* obj : wwiser::hirc_items(root)) {
            if (obj->name() != "CAkMusicTrack") {
                continue;
            }
            for (const auto* node : wwiser::find_all(*obj, wwiser::NodeQuery::named("AkTrackSrcInfo"))) {
                if (node->kind() != wwiser::NodeKind::Object) {
                    continue;
                }
                const auto* src = wwiser::direct_field(*node, "sourceID");
                const auto* dur = wwiser::direct_field(*node, "fSrcDuration");
                if (src && dur && src->int_value() == media_id) {
                    return dur;
                }
            }
        }
        return nullptr;
    };

    Workspace ws;
    const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, false}};
    ws.add(load_inputs(inputs, {}, {}));
    const auto* orig_field = find_duration_field(*ws.banks()[0].root, 83564793);
    REQUIRE(orig_field != nullptr);
    const double orig_dur = wwiser::as_number(orig_field->value()).value();

    ws.replace_media(83564793, make_pcm_wem(100, 0x33), "100ms.wem");
    const auto* auto_field = find_duration_field(*ws.banks()[0].root, 83564793);
    REQUIRE(auto_field != nullptr);
    CHECK(std::abs(wwiser::as_number(auto_field->value()).value() - 100.0) < 0.01);

    ws.set_field(*auto_field, 98.25);
    const auto* manual_field = find_duration_field(*ws.banks()[0].root, 83564793);
    CHECK(std::abs(wwiser::as_number(manual_field->value()).value() - 98.25) < 0.01);

    ProjectSource src;
    src.game_folder = dir.path;
    src.export_options.folder = dir.path / "out";
    std::vector<fs::path> missing;
    save_mod_project(ws, src, project_file, missing);

    // Undo / redo toggles between 100 and 98.25.
    REQUIRE(ws.undo().has_value());
    CHECK(std::abs(wwiser::as_number(find_duration_field(*ws.banks()[0].root, 83564793)->value()).value() - 100.0) <
          0.01);
    REQUIRE(ws.redo().has_value());
    CHECK(std::abs(wwiser::as_number(find_duration_field(*ws.banks()[0].root, 83564793)->value()).value() - 98.25) <
          0.01);

    // Reopen fresh bank and apply project: manual 98.25 must survive.
    const ZipReader archive(project_file);
    const auto project = read_mod_project(archive, project_file);
    REQUIRE(project.changes.size() == 2);
    CHECK(project.changes[0].kind == RecordKind::Media);
    CHECK(project.changes[1].kind == RecordKind::Field);

    Workspace ws_reapply;
    ws_reapply.add(load_inputs(inputs, {}, {}));
    const auto results = apply_mod_project(ws_reapply, project, archive, {});
    REQUIRE(results.size() == 2);
    CHECK(results[0].status == ApplyStatus::Applied);
    CHECK(results[1].status == ApplyStatus::Applied);
    CHECK(std::abs(wwiser::as_number(find_duration_field(*ws_reapply.banks()[0].root, 83564793)->value()).value() -
                   98.25) < 0.01);

    // Manual return to original duration must also be saved in .wqmod.
    ws_reapply.set_field(*find_duration_field(*ws_reapply.banks()[0].root, 83564793), orig_dur);
    const auto project_orig = dir.path / "music_orig.wqmod";
    save_mod_project(ws_reapply, src, project_orig, missing);
    const ZipReader archive2(project_orig);
    const auto p2 = read_mod_project(archive2, project_orig);
    REQUIRE(p2.changes.size() == 2);
    Workspace ws_check;
    ws_check.add(load_inputs(inputs, {}, {}));
    (void)apply_mod_project(ws_check, p2, archive2, {});
    CHECK(std::abs(wwiser::as_number(find_duration_field(*ws_check.banks()[0].root, 83564793)->value()).value() -
                   orig_dur) < 0.01);
}

TEST_CASE("Embedded WAV source survives re-encoding and resaving a wqmod") {
    TempDir dir("wq_preserve_wav_source");
    const auto pcm_wem = make_pcm_wem(100, 0x11);
    const auto new_pcm_wem = make_pcm_wem(120, 0x22);
    const auto vorbis_wem = make_vorbis_wem(100, 0x33);
    const auto reencoded_wem = make_vorbis_wem(120, 0x44);
    const std::vector<std::uint8_t> fake_wav = {'R', 'I', 'F', 'F', 1, 2, 3, 4, 'W', 'A', 'V', 'E'};

    const auto bank_v1 = dir.path / "v1" / "Test.bnk";
    const auto bank_v2 = dir.path / "v2" / "Test.bnk";
    const auto wav_file = dir.path / "sound.wav";
    const auto project1 = dir.path / "p1.wqmod";
    const auto project2 = dir.path / "p2.wqmod";
    write_raw(bank_v1, single_sound_bank(1001, 10001, 30001, wwiser::MediaStorage::Bank, 0x00010001, pcm_wem));
    write_raw(bank_v2, single_sound_bank(1001, 10001, 30001, wwiser::MediaStorage::Bank, 0x00040001, vorbis_wem));
    write_raw(wav_file, fake_wav);

    Workspace ws1;
    const InputFile in1[] = {{bank_v1, bank_v1.parent_path(), FileKind::Bank, false}};
    ws1.add(load_inputs(in1, {}, {}));
    ws1.replace_media(30001, new_pcm_wem, wav_file);
    ProjectSource src1;
    src1.game_folder = bank_v1.parent_path();
    std::vector<fs::path> missing1;
    save_mod_project(ws1, src1, project1, missing1);
    CHECK(missing1.empty());

    // Remove the WAV from disk before applying to the updated Vorbis bank.
    fs::remove(wav_file);

    const ZipReader archive1(project1);
    auto p1 = read_mod_project(archive1, project1);
    REQUIRE(p1.changes.size() == 1);
    REQUIRE_FALSE(p1.changes.front().source.empty());
    p1.game_folder = bank_v2.parent_path();

    Workspace ws2;
    const InputFile in2[] = {{bank_v2, bank_v2.parent_path(), FileKind::Bank, false}};
    ws2.add(load_inputs(in2, {}, {}));
    bool reencoded = false;
    const auto results = apply_mod_project(
        ws2, p1, archive1,
        [&](std::span<const std::uint8_t>, std::vector<std::uint8_t> src_bytes, const fs::path&) {
            reencoded = true;
            CHECK(src_bytes == fake_wav);
            return reencoded_wem;
        });
    REQUIRE(reencoded);
    REQUIRE(results.size() == 1);
    CHECK(results.front().status == ApplyStatus::Warning);
    CHECK(results.front().reason == ApplyReason::Reencoded);

    ProjectSource src2;
    src2.game_folder = bank_v2.parent_path();
    src2.previous = project1;
    std::vector<fs::path> missing2;
    save_mod_project(ws2, src2, project2, missing2);
    CHECK(missing2.empty());

    const ZipReader archive2(project2);
    const auto p2 = read_mod_project(archive2, project2);
    REQUIRE(p2.changes.size() == 1);
    CHECK_FALSE(p2.changes.front().source.empty());
    CHECK(archive2.read(p2.changes.front().source) == fake_wav);
}

TEST_CASE("save_mod_project preserves skipped changes and missing files in order") {
    TempDir dir("wq_preserve_skipped");
    const auto bank_a = dir.path / "A.bnk";
    const auto bank_b = dir.path / "B.bnk";
    const auto project1 = dir.path / "p1.wqmod";
    const auto project2 = dir.path / "p2.wqmod";
    write_raw(bank_a, switch_and_random_bank(1, 0));
    write_raw(bank_b, switch_and_random_bank(2, 0));

    Workspace ws_full;
    const InputFile both[] = {{bank_a, dir.path, FileKind::Bank, false}, {bank_b, dir.path, FileKind::Bank, false}};
    ws_full.add(load_inputs(both, {}, {}));
    ws_full.set_field(*wwiser::find_field(*hirc_object(*ws_full.banks()[0].root, 4001), "DirectParentID"),
                      std::int64_t{3003});
    ws_full.set_field(*wwiser::find_field(*hirc_object(*ws_full.banks()[1].root, 4001), "DirectParentID"),
                      std::int64_t{3002});
    ProjectSource src_full;
    src_full.game_folder = dir.path;
    std::vector<fs::path> missing;
    save_mod_project(ws_full, src_full, project1, missing);

    const ZipReader archive1(project1);
    const auto p1 = read_mod_project(archive1, project1);
    REQUIRE(p1.changes.size() == 2);

    Workspace ws_partial;
    const InputFile only_a[] = {{bank_a, dir.path, FileKind::Bank, false}};
    ws_partial.add(load_inputs(only_a, {}, {}));
    const auto results = apply_mod_project(ws_partial, p1, archive1, {});
    REQUIRE(results.size() == 2);
    CHECK(results[0].status == ApplyStatus::Applied);
    CHECK(results[1].status == ApplyStatus::Skipped);

    ProjectSource src_partial;
    src_partial.game_folder = dir.path;
    src_partial.previous = project1;
    src_partial.preserved_game_folder = p1.game_folder;
    for (const auto& f : p1.files) {
        if (!find_project_file(ws_partial, p1.game_folder, f)) {
            src_partial.preserved_files.push_back(f);
        }
    }
    src_partial.preserved_changes.push_back({1, p1.changes[1]});
    ws_partial.set_field(*wwiser::find_field(*hirc_object(*ws_partial.banks()[0].root, 4002), "DirectParentID"),
                         std::int64_t{3003});
    save_mod_project(ws_partial, src_partial, project2, missing);

    const ZipReader archive2(project2);
    const auto p2 = read_mod_project(archive2, project2);
    REQUIRE(p2.files.size() == 2);
    REQUIRE(p2.changes.size() == 3);
    CHECK(p2.changes[0].file.path == "A.bnk");
    CHECK(p2.changes[1].file.path == "B.bnk");
    CHECK(p2.changes[2].file.path == "A.bnk");
}

TEST_CASE("Workspace::save preflight rejects directory target without modifying earlier files") {
    TempDir dir("wq_save_preflight_dir");
    const auto a = dir.path / "A.bnk";
    const auto b = dir.path / "B.bnk";
    const auto out = dir.path / "out";
    const auto orig_a = switch_and_random_bank(1, 0);
    const auto orig_b = switch_and_random_bank(2, 0);
    write_raw(a, orig_a);
    write_raw(b, orig_b);
    write_raw(out / "A.bnk", orig_a);
    fs::create_directories(out / "B.bnk");  // collides with target file B.bnk

    Workspace ws;
    const InputFile inputs[] = {{a, dir.path, FileKind::Bank, true}, {b, dir.path, FileKind::Bank, true}};
    ws.add(load_inputs(inputs, {}, {}));
    ws.set_field(*wwiser::find_field(*hirc_object(*ws.banks()[0].root, 4001), "DirectParentID"), std::int64_t{3003});
    ws.set_field(*wwiser::find_field(*hirc_object(*ws.banks()[1].root, 4001), "DirectParentID"), std::int64_t{3002});

    const auto report = ws.save(SaveOptions{.folder = out});
    CHECK_FALSE(report.errors.empty());
    CHECK(report.written.empty());
    CHECK(read_bytes(out / "A.bnk") == orig_a);
}

TEST_CASE("apply_mod_project batches consecutive media replacements and preserves repeated media ID order") {
    TempDir dir("wq_batch_apply_media");
    const auto bank_path = dir.path / "Test.bnk";
    const auto project_file = dir.path / "batch.wqmod";
    write_raw(bank_path, switch_and_random_bank(1234, 0));

    const auto wem_5001 = make_pcm_wem(30, 0x11);
    const auto wem_5002 = make_pcm_wem(40, 0x22);
    const auto wem_5003 = make_pcm_wem(50, 0x33);

    Workspace ws_create;
    const InputFile inputs[] = {{bank_path, dir.path, FileKind::Bank, false}};
    ws_create.add(load_inputs(inputs, {}, {}));
    ws_create.replace_media(5001, wem_5001, "a.wem");
    ws_create.replace_media(5002, wem_5002, "b.wem");
    ws_create.replace_media(5003, wem_5003, "c.wem");

    ProjectSource src;
    src.game_folder = dir.path;
    std::vector<fs::path> missing;
    save_mod_project(ws_create, src, project_file, missing);

    const ZipReader archive(project_file);
    auto project = read_mod_project(archive, project_file);
    REQUIRE(project.changes.size() == 3);
    // Append a second replacement for 5001 to force a batch flush before reusing the same ID.
    project.changes.push_back(project.changes[0]);
    project.changes.back().original = content_hash(wem_5001);

    Workspace ws_apply;
    ws_apply.add(load_inputs(inputs, {}, {}));
    const auto results = apply_mod_project(ws_apply, project, archive, {});
    REQUIRE(results.size() == 4);
    for (const auto& r : results) {
        CHECK(r.status == ApplyStatus::Applied);
    }
    CHECK(ws_apply.media_bytes(ws_apply.locate_media(5001).front()) == wem_5001);
    CHECK(ws_apply.media_bytes(ws_apply.locate_media(5002).front()) == wem_5002);
    CHECK(ws_apply.media_bytes(ws_apply.locate_media(5003).front()) == wem_5003);
    CHECK(ws_apply.undo().has_value());
    CHECK(ws_apply.undo().has_value());
    CHECK(ws_apply.undo().has_value());
}

TEST_CASE("Workspace::revert_blockers matches per-index revert_blocker across mixed edits") {
    TempDir dir("wq_revert_blockers_equiv");
    const auto bank_a = dir.path / "A.bnk";
    const auto bank_b = dir.path / "B.bnk";
    const auto pck_path = dir.path / "S.pck";
    const auto bytes_a = switch_and_random_bank(1, 0);
    const auto bytes_b = switch_and_random_bank(2, 0);
    write_raw(bank_a, bytes_a);
    write_raw(bank_b, bytes_b);
    write_raw(pck_path, localized_package(bytes_a, 1));

    Workspace ws;
    const InputFile inputs[] = {{bank_a, dir.path, FileKind::Bank, true},
                                {bank_b, dir.path, FileKind::Bank, true},
                                {pck_path, dir.path, FileKind::Package, true}};
    ws.add(load_inputs(inputs, {}, {}));

    ws.set_field(*wwiser::find_field(*hirc_object(*ws.banks()[0].root, 4001), "DirectParentID"), std::int64_t{3003});
    ws.replace_media(5001, make_pcm_wem(30, 0x11), "a.wem");
    ws.set_field(*wwiser::find_field(*hirc_object(*ws.banks()[1].root, 4001), "DirectParentID"), std::int64_t{3002});
    ws.add_property(*hirc_object(*ws.banks()[0].root, 4001), "Volume", -3.0);
    ws.set_field(*wwiser::find_field(*hirc_object(*ws.banks()[0].root, 4002), "DirectParentID"), std::int64_t{3003});
    ws.add_variant(*hirc_object(*ws.banks()[0].root, 3001), *hirc_object(*ws.banks()[0].root, 4001),
                   make_pcm_wem(25, 0x22), "v.wem", {});
    const auto added_media = ws.changes().back().media;
    ws.replace_media(added_media, make_pcm_wem(35, 0x33), "v2.wem");

    const auto batch = ws.revert_blockers();
    REQUIRE(batch.size() == ws.changes().size());
    for (std::size_t i = 0; i < batch.size(); ++i) {
        CAPTURE(i);
        CHECK(batch[i] == ws.revert_blocker(i));
    }
}

TEST_CASE("History counts unique SharedBytes audio buffers against its memory budget") {
    constexpr std::size_t kOneMiB = std::size_t{1} << 20;
    const SharedBytes buf_a(std::vector<std::uint8_t>(kOneMiB, 0x11));
    const SharedBytes buf_b(std::vector<std::uint8_t>(kOneMiB, 0x22));

    std::vector<Change> live;
    History history;
    history.set_live_changes(&live);

    // Sharing the same buffer across original/replacement/stored counts it only once.
    Change c1;
    c1.kind = ChangeKind::Media;
    c1.original = buf_a;
    c1.replacement = buf_b;
    c1.stored = buf_b;
    history.begin();
    history.record({0, std::nullopt, c1});
    history.end();
    CHECK(history.memory() == 2 * kOneMiB);

    // Live buffers pinned in Workspace::changes_ are excluded from reclaimable history memory.
    live.push_back(c1);
    CHECK(history.memory() == 0);
    live.clear();
    CHECK(history.memory() == 2 * kOneMiB);

    // Exceeding kMaxMemory (512 MiB) evicts the oldest undo step(s).
    constexpr std::size_t kChunk = std::size_t{190} << 20;
    History big;
    for (int i = 0; i < 3; ++i) {
        Change step_change;
        step_change.kind = ChangeKind::Media;
        step_change.replacement = SharedBytes(std::vector<std::uint8_t>(kChunk, static_cast<std::uint8_t>(i)));
        big.begin();
        big.record({0, std::nullopt, step_change});
        big.end();
    }
    CHECK(big.undo_count() == 2);
    CHECK(big.memory() <= History::kMaxMemory);
}

TEST_CASE("SoundSeed Air Wind and Woosh parser, layouts, and U16 BlockValue") {
    const auto put_u8 = [](std::vector<std::uint8_t>& out, std::uint8_t v) { out.push_back(v); };
    const auto put_u16 = [](std::vector<std::uint8_t>& out, std::uint16_t v, bool be = false) {
        if (be) {
            out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
            out.push_back(static_cast<std::uint8_t>(v & 0xFF));
        } else {
            out.push_back(static_cast<std::uint8_t>(v & 0xFF));
            out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFF));
        }
    };
    const auto put_u32 = [](std::vector<std::uint8_t>& out, std::uint32_t v, bool be = false) {
        for (int i = 0; i < 4; ++i) {
            const int shift = be ? (3 - i) * 8 : i * 8;
            out.push_back(static_cast<std::uint8_t>((v >> shift) & 0xFF));
        }
    };
    const auto put_f32 = [&](std::vector<std::uint8_t>& out, float v, bool be = false) {
        put_u32(out, std::bit_cast<std::uint32_t>(v), be);
    };

    const auto make_wind = [&](bool with_items, bool be = false) {
        std::vector<std::uint8_t> b;
        put_f32(b, 12.0f, be);  // Duration
        put_f32(b, 2.5f, be);   // DurationRandom
        put_u16(b, 2, be);      // ChannelMask = 4.0
        put_f32(b, 4.0f, be);   // MinDistance
        put_f32(b, 2.0f, be);   // AttenuationRollOff
        put_f32(b, 0.75f, be);  // VelocityDynamicRange
        put_f32(b, 1.5f, be);   // PlaybackRate
        for (int i = 0; i < 7; ++i) {
            put_f32(b, static_cast<float>(i), be);  // value
            put_f32(b, 0.0f, be);                   // random
            put_u8(b, i == 0 && with_items ? 1 : 0);
        }
        REQUIRE(b.size() == kSoundSeedWindPrefixSize);
        if (!with_items) {
            put_u16(b, 0, be);      // 0 deflectors
            put_f32(b, 10.0f, be);  // max_distance
            put_u16(b, 0, be);      // 0 curves
            return b;
        }
        put_u16(b, 2, be);      // 2 deflectors
        put_f32(b, 20.0f, be);  // max_distance
        // Deflector 0: distance=10, angle=90 deg -> PanX=50, PanY=0
        put_f32(b, 10.0f, be);
        put_f32(b, 90.0f, be);
        put_f32(b, 300.0f, be);
        put_f32(b, 2.0f, be);
        put_f32(b, -3.0f, be);
        // Deflector 1: distance=0 -> PanX=0, PanY=0
        put_f32(b, 0.0f, be);
        put_f32(b, 0.0f, be);
        put_f32(b, 440.0f, be);
        put_f32(b, 10.0f, be);
        put_f32(b, 0.0f, be);
        // 1 curve: AverageVelocity (id 0), 2 points
        put_u16(b, 1, be);
        put_u32(b, 0, be);
        put_u16(b, 2, be);
        put_f32(b, 0.0f, be);
        put_f32(b, -100.0f, be);
        put_u32(b, 4, be);
        put_f32(b, 12.0f, be);
        put_f32(b, 500.0f, be);
        put_u32(b, 4, be);
        return b;
    };

    const auto make_woosh = [&](bool with_items, bool be = false) {
        std::vector<std::uint8_t> b;
        put_f32(b, 2.0f, be);   // Duration
        put_f32(b, 0.5f, be);   // DurationRandom
        put_u16(b, 2, be);      // ChannelMask = 4.0
        put_f32(b, 15.0f, be);  // MinDistance
        put_f32(b, 2.5f, be);   // AttenuationRollOff
        put_f32(b, 0.8f, be);   // VelocityDynamicRange
        put_f32(b, 1.25f, be);  // PlaybackRate
        put_u16(b, 2, be);      // NoiseColor = Red
        put_f32(b, 0.25f, be);  // SpeedPointTimeRandom
        put_f32(b, 5.0f, be);   // SpeedPointSpeedRandom
        put_u8(b, 0);           // DistanceAttenuation = false
        put_u16(b, 4, be);      // Oversampling = 4
        for (int i = 0; i < 4; ++i) {
            put_f32(b, 0.0f, be);
            put_f32(b, 0.0f, be);
            put_u8(b, i == 0 && with_items ? 1 : 0);
        }
        REQUIRE(b.size() == kSoundSeedWooshPrefixSize);
        if (!with_items) {
            put_u16(b, static_cast<std::uint16_t>(-1), be);  // anchor = -1
            put_u16(b, 0, be);                               // 0 deflectors
            put_u16(b, 0, be);                               // 0 curves
            put_u16(b, 0, be);                               // 0 path points (no total_distance)
            return b;
        }
        put_u16(b, 1, be);  // anchor = 1
        put_u16(b, 2, be);  // 2 deflectors
        put_f32(b, 300.0f, be);
        put_f32(b, 3.0f, be);
        put_f32(b, -6.0f, be);
        put_f32(b, 1200.0f, be);
        put_f32(b, 8.0f, be);
        put_f32(b, 6.0f, be);
        put_u16(b, 1, be);  // 1 curve: Speed (id 0)
        put_u32(b, 0, be);
        put_u16(b, 2, be);
        put_f32(b, 0.0f, be);
        put_f32(b, 10.0f, be);
        put_u32(b, 8, be);  // Exp3
        put_f32(b, 2.0f, be);
        put_f32(b, 40.0f, be);
        put_u32(b, 4, be);
        put_u16(b, 2, be);     // 2 path points
        put_f32(b, 1.0f, be);  // total_distance
        put_f32(b, 0.0f, be);
        put_f32(b, -0.5f, be);
        put_f32(b, 0.25f, be);
        put_f32(b, 1.0f, be);
        put_f32(b, 0.5f, be);
        put_f32(b, -0.25f, be);
        return b;
    };

    const auto* wind_layout = plugin_layout(kSoundSeedWind);
    const auto* woosh_layout = plugin_layout(kSoundSeedWoosh);
    REQUIRE(wind_layout != nullptr);
    REQUIRE(woosh_layout != nullptr);
    CHECK(params_size(*wind_layout) == kSoundSeedWindPrefixSize);
    CHECK(params_size(*woosh_layout) == kSoundSeedWooshPrefixSize);

    // Valid Wind (little-endian and big-endian, full and empty).
    for (const bool be : {false, true}) {
        const auto wind_bytes = make_wind(true, be);
        const auto wind = parse_soundseed_wind(wind_bytes, be);
        REQUIRE(wind.has_value());
        CHECK(wind->max_distance == 20.0f);
        REQUIRE(wind->deflectors.size() == 2);
        const auto [px, py] = wind->deflectors[0].pan(wind->max_distance);
        CHECK(std::abs(px - 50.0) < 1e-6);
        CHECK(py == 0.0);
        CHECK(wind->deflectors[1].pan(wind->max_distance) == std::pair{0.0, 0.0});
        REQUIRE(wind->curves.size() == 1);
        CHECK(wind->curves[0].project_name == "AverageVelocity");
        const auto decoded = decode_params(*wind_layout, wind_bytes, be);
        REQUIRE(decoded.has_value());
        CHECK((*decoded)[2].param->name == "ChannelMask");
        CHECK((*decoded)[2].value == 2.0);
    }
    const auto wind_empty = make_wind(false);
    REQUIRE(parse_soundseed_wind(wind_empty).has_value());
    CHECK(parse_soundseed_wind(wind_empty)->deflectors.empty());
    CHECK(parse_soundseed_wind(wind_empty)->curves.empty());

    // Valid Woosh (little-endian and big-endian, full and empty with no total_distance).
    for (const bool be : {false, true}) {
        const auto woosh_bytes = make_woosh(true, be);
        const auto woosh = parse_soundseed_woosh(woosh_bytes, be);
        REQUIRE(woosh.has_value());
        CHECK(woosh->anchor_index == 1);
        REQUIRE(woosh->deflectors.size() == 2);
        REQUIRE(woosh->curves.size() == 1);
        CHECK(woosh->curves[0].project_name == "Speed");
        REQUIRE(woosh->path.size() == 2);
        const auto decoded = decode_params(*woosh_layout, woosh_bytes, be);
        REQUIRE(decoded.has_value());
        CHECK((*decoded)[7].param->name == "NoiseColor");
        CHECK((*decoded)[7].value == 2.0);
        CHECK((*decoded)[11].param->name == "Oversampling");
        CHECK((*decoded)[11].value == 4.0);
    }
    const auto woosh_empty = make_woosh(false);
    REQUIRE(parse_soundseed_woosh(woosh_empty).has_value());
    CHECK(parse_soundseed_woosh(woosh_empty)->path.empty());

    // Reject malformed blocks.
    auto bad_wind = make_wind(true);
    bad_wind.push_back(0);  // trailing garbage
    CHECK_FALSE(parse_soundseed_wind(bad_wind).has_value());
    CHECK(block_params(*wind_layout, bad_wind).empty());

    auto trunc_wind = make_wind(true);
    trunc_wind.pop_back();
    CHECK_FALSE(parse_soundseed_wind(trunc_wind).has_value());

    auto dup_curve_wind = make_wind(false);
    dup_curve_wind.resize(kSoundSeedWindPrefixSize + 6);
    put_u16(dup_curve_wind, 2);  // 2 curves with same id=0
    for (int i = 0; i < 2; ++i) {
        put_u32(dup_curve_wind, 0);
        put_u16(dup_curve_wind, 2);
        put_f32(dup_curve_wind, 0.0f);
        put_f32(dup_curve_wind, 0.0f);
        put_u32(dup_curve_wind, 4);
        put_f32(dup_curve_wind, 1.0f);
        put_f32(dup_curve_wind, 1.0f);
        put_u32(dup_curve_wind, 4);
    }
    CHECK_FALSE(parse_soundseed_wind(dup_curve_wind).has_value());

    auto unknown_curve_wind = make_wind(false);
    unknown_curve_wind.resize(kSoundSeedWindPrefixSize + 6);
    put_u16(unknown_curve_wind, 1);
    put_u32(unknown_curve_wind, 99);
    put_u16(unknown_curve_wind, 2);
    put_f32(unknown_curve_wind, 0.0f);
    put_f32(unknown_curve_wind, 0.0f);
    put_u32(unknown_curve_wind, 4);
    put_f32(unknown_curve_wind, 1.0f);
    put_f32(unknown_curve_wind, 1.0f);
    put_u32(unknown_curve_wind, 4);
    CHECK_FALSE(parse_soundseed_wind(unknown_curve_wind).has_value());

    auto bad_shape_wind = make_wind(true);
    bad_shape_wind.back() = 1;  // shape >= 0x01000000
    CHECK_FALSE(parse_soundseed_wind(bad_shape_wind).has_value());

    auto nan_wind = make_wind(true);
    const auto nan_bits = std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN());
    for (std::size_t i = 0; i < 4; ++i) {
        nan_wind[kSoundSeedWindPrefixSize + 2 + i] = static_cast<std::uint8_t>((nan_bits >> (8 * i)) & 0xFF);
    }
    CHECK_FALSE(parse_soundseed_wind(nan_wind).has_value());

    auto bad_anchor_woosh = make_woosh(true);
    bad_anchor_woosh[kSoundSeedWooshPrefixSize] = 5;  // >= deflector_count (2)
    CHECK_FALSE(parse_soundseed_woosh(bad_anchor_woosh).has_value());
    CHECK(block_params(*woosh_layout, bad_anchor_woosh).empty());

    auto trailing_woosh = make_woosh(false);
    put_f32(trailing_woosh, 0.0f);  // unexpected total_distance when path_count == 0
    CHECK_FALSE(parse_soundseed_woosh(trailing_woosh).has_value());

    // Verify BlockValue U16 read/write via a parsed SoundSeed Wind CAkFxCustom.
    BankBuilder fx_body;
    fx_body.u32(7001).u32(static_cast<std::uint32_t>(kSoundSeedWind));
    const auto fx_params = make_wind(false);
    fx_body.u32(static_cast<std::uint32_t>(fx_params.size()));
    for (const auto byte : fx_params) {
        fx_body.u8(byte);
    }
    fx_body.u8(0).u16(0).u16(0).u16(0);  // media, rtpcs, state props, state groups
    BankBuilder hirc;
    hirc.u32(1).u8(0x11).u32(static_cast<std::uint32_t>(fx_body.data().size()));
    for (const auto byte : fx_body.data()) {
        hirc.u8(byte);
    }
    BankBuilder bkhd;
    bkhd.u32(135).u32(4242).u32(0).u32(0).u32(0);
    BankBuilder bank;
    bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);
    const auto parsed_bank = wwiser::parse_bank(bank.data(), "wind.bnk", "");
    REQUIRE(parsed_bank->error_count() == 0);
    const auto* fx_obj = wwiser::find_hirc_object(*parsed_bank, 7001);
    REQUIRE(fx_obj != nullptr);
    const auto pf = plugin_fields(*fx_obj);
    REQUIRE(pf.plugin == wind_layout);
    REQUIRE(pf.fields.size() == wind_layout->params.size());
    REQUIRE(pf.fields[2].param->name == "ChannelMask");
    REQUIRE(pf.fields[2].block.has_value());
    CHECK(pf.fields[2].block->type == wwiser::FieldType::U16);
    CHECK(std::get<std::int64_t>(pf.fields[2].value()) == 2);
    const auto updated = with_block_value(*pf.fields[2].field, *pf.fields[2].block, std::int64_t{0});
    CHECK(updated[8] == 0);
    CHECK(updated[9] == 0);
}

TEST_CASE("name_coverage counts unique CAkEvent and CAkDialogueEvent names separately") {
    const auto add_obj = [](BankBuilder& hirc, std::uint8_t type, const BankBuilder& body) {
        hirc.u8(type).u32(static_cast<std::uint32_t>(body.data().size()));
        for (const auto byte : body.data()) {
            hirc.u8(byte);
        }
    };
    const auto make_event = [](std::uint32_t id) {
        BankBuilder ev;
        ev.u32(id).u8(0);  // ulID, 0 actions
        return ev;
    };
    const auto make_dialogue_event = [](std::uint32_t id) {
        BankBuilder dev;
        dev.u32(id).u8(100).u32(0).u32(12).u8(0);  // uID, uProbability, uTreeDepth, uTreeDataSize, uMode
        dev.u32(0).u32(0).u32(0);                  // empty root decision tree node (12 bytes)
        dev.u8(0).u8(0);                           // empty prop bundles
        return dev;
    };
    const auto make_sound = [](std::uint32_t id) {
        BankBuilder sound;
        sound.u32(id).u32(0x00010001).u8(0).u32(0).u32(0).u8(0);
        sound.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
        sound.u8(0).u8(0);
        sound.u8(0);
        sound.u8(0).u32(0);
        sound.u8(0).u8(0).u16(0).u8(0).u8(0);
        sound.u8(0).u8(0);
        sound.u16(0);
        return sound;
    };

    const auto named_ev = wwiser::fnv::hash("ev_named");
    const auto unnamed_ev = wwiser::fnv::hash("ev_unnamed");
    const auto named_dev = wwiser::fnv::hash("dev_named");
    const auto unnamed_sound = wwiser::fnv::hash("snd_unnamed");

    const auto make_bank = [&](std::uint32_t bank_id, bool include_extra) {
        BankBuilder hirc;
        hirc.u32(include_extra ? 4 : 2);
        add_obj(hirc, 0x04, make_event(named_ev));  // duplicated across both banks
        add_obj(hirc, 0x04, make_event(unnamed_ev));
        if (include_extra) {
            add_obj(hirc, 0x0F, make_dialogue_event(named_dev));
            add_obj(hirc, 0x02, make_sound(unnamed_sound));
        }
        BankBuilder bkhd;
        bkhd.u32(135).u32(bank_id).u32(0).u32(0).u32(0);
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);
        return bank.data();
    };

    const auto bank1 = wwiser::parse_bank(make_bank(1, true), "b1.bnk", "");
    const auto bank2 = wwiser::parse_bank(make_bank(2, false), "b2.bnk", "");
    REQUIRE(bank1->error_count() == 0);
    REQUIRE(bank2->error_count() == 0);

    wwiser::Names names;
    names.add(std::nullopt, "ev_named");
    names.add(std::nullopt, "dev_named");

    const wwiser::Root* const roots[] = {bank1.get(), bank2.get()};
    const auto cov = name_coverage(roots, names);
    CHECK(cov.total == 6);         // 4 objects in bank1 + 2 in bank2
    CHECK(cov.named == 3);         // ev_named twice + dev_named once
    CHECK(cov.events_total == 3);  // unique: ev_named, ev_unnamed, dev_named
    CHECK(cov.events_named == 2);  // unique: ev_named, dev_named
}

TEST_CASE("Wwise 2026 Meter decodes 40-byte block, Reflect splits at v141, and 2025 properties exist") {
    constexpr std::int64_t kMeterFx = (129 << 16) | kPluginEffect;
    constexpr std::int64_t kReflectFx = (171 << 16) | kPluginEffect;

    const auto* meter_2025 = plugin_layout(kMeterFx, 32, 172);
    const auto* meter_2026 = plugin_layout(kMeterFx, 40, 176);
    REQUIRE(meter_2025 != nullptr);
    REQUIRE(meter_2026 != nullptr);
    CHECK(params_size(*meter_2025) == 32);
    CHECK(params_size(*meter_2026) == 40);

    auto write_u32_at = [](std::vector<std::uint8_t>& buf, std::size_t off, std::uint32_t value) {
        for (std::size_t i = 0; i < 4; ++i) {
            buf[off + i] = static_cast<std::uint8_t>(value >> (i * 8));
        }
    };
    auto write_f32_at = [&](std::vector<std::uint8_t>& buf, std::size_t off, float value) {
        write_u32_at(buf, off, std::bit_cast<std::uint32_t>(value));
    };

    std::vector<std::uint8_t> block(40);
    block[0] = 1;  // MeterMode = RMS
    block[1] = 0;  // MeterScope = Global
    block[6] = 1;  // ApplyDownstreamVolume
    block[7] = 1;  // InfiniteHold
    write_u32_at(block, 12, 12345u);
    write_f32_at(block, 16, 0.25f);   // AttackTime
    write_f32_at(block, 20, 0.5f);    // Hold
    write_f32_at(block, 24, 0.75f);   // ReleaseTime
    write_f32_at(block, 28, -48.0f);  // Min
    write_f32_at(block, 32, 6.0f);    // Max
    write_f32_at(block, 36, -3.5f);   // Gain

    const auto decoded = decode_params(*meter_2026, block, false);
    REQUIRE(decoded.has_value());
    REQUIRE(decoded->size() == 11);
    auto find_param = [&](std::string_view name) -> const PluginValue* {
        const auto it =
            std::ranges::find_if(*decoded, [&](const PluginValue& item) { return item.param->name == name; });
        return it == decoded->end() ? nullptr : &*it;
    };
    REQUIRE(find_param("MeterMode"));
    CHECK(find_param("MeterMode")->value == 1.0);
    REQUIRE(find_param("ApplyDownstreamVolume"));
    CHECK(find_param("ApplyDownstreamVolume")->value == 1.0);
    REQUIRE(find_param("InfiniteHold"));
    CHECK(find_param("InfiniteHold")->value == 1.0);
    const auto gp = std::ranges::find_if(
        *decoded, [](const PluginValue& item) { return item.param->kind == ParamKind::GameParameter; });
    REQUIRE(gp != decoded->end());
    CHECK(gp->value == 12345.0);
    REQUIRE(find_param("AttackTime"));
    CHECK(find_param("AttackTime")->value == 0.25);
    REQUIRE(find_param("Hold"));
    CHECK(find_param("Hold")->value == 0.5);
    REQUIRE(find_param("ReleaseTime"));
    CHECK(find_param("ReleaseTime")->value == 0.75);
    REQUIRE(find_param("Min"));
    CHECK(find_param("Min")->value == -48.0);
    REQUIRE(find_param("Max"));
    CHECK(find_param("Max")->value == 6.0);
    REQUIRE(find_param("Gain"));
    CHECK(find_param("Gain")->param->rtpc_id == 106);
    CHECK(find_param("Gain")->value == -3.5);

    // Reject 32-byte block under v176, custom mixdown, and non-zero InputGain.
    CHECK_FALSE(decode_params(*meter_2026, std::span(block).first(32), false).has_value());
    auto bad_mixdown = block;
    write_u32_at(bad_mixdown, 2, 1u);
    CHECK_FALSE(decode_params(*meter_2026, bad_mixdown, false).has_value());
    auto bad_input_gain = block;
    write_f32_at(bad_input_gain, 8, 1.0f);
    CHECK_FALSE(decode_params(*meter_2026, bad_input_gain, false).has_value());

    // Reflect v2019 layout applies up to v141 only.
    CHECK(plugin_layout(kReflectFx, 0, 140) != nullptr);
    CHECK(plugin_layout(kReflectFx, 0, 141) != nullptr);
    CHECK(plugin_layout(kReflectFx, 0, 145) == nullptr);

    // Wwise 2025 display/edit properties (not exported).
    const auto* out_hsf = property_info("OutputBusHSF");
    REQUIRE(out_hsf != nullptr);
    CHECK(out_hsf->group == ParamGroup::Routing);
    CHECK(out_hsf->exported == PropExport::None);
    REQUIRE(out_hsf->edit.range.has_value());
    CHECK(out_hsf->edit.range->min == -200.0);
    CHECK(out_hsf->edit.range->max == 200.0);

    const auto* aux_hsf = property_info("GameAuxSendHSF");
    REQUIRE(aux_hsf != nullptr);
    CHECK(aux_hsf->group == ParamGroup::Routing);
    CHECK(aux_hsf->exported == PropExport::None);
    REQUIRE(aux_hsf->edit.range.has_value());
    CHECK(aux_hsf->edit.range->min == -200.0);
    CHECK(aux_hsf->edit.range->max == 200.0);

    const auto* atten_scale = property_info("AttenuationDistanceScaling");
    REQUIRE(atten_scale != nullptr);
    CHECK(atten_scale->group == ParamGroup::Positioning);
    CHECK(atten_scale->exported == PropExport::None);
    CHECK(atten_scale->audio_default == 1.0);
    REQUIRE(atten_scale->edit.range.has_value());
    CHECK(atten_scale->edit.range->min == 0.01);
    CHECK(atten_scale->edit.range->max == 100.0);
}

TEST_CASE("find_linked_files finds RIFF/WAVE .ogg and .wav loose media only for legacy banks") {
    const auto make_v46_sound = [](std::uint32_t sound_id, std::uint32_t media_id) {
        BankBuilder snd;
        snd.u32(sound_id).u32(0x00040001).u32(1);  // ulID, Vorbis, StreamType=Streaming (v<=88)
        snd.u32(48000).u32(0x04400003);             // AkAudioFormat
        snd.u32(media_id).u32(media_id).u8(0);      // AkMediaInformation (sourceID, uFileID, uSourceBits)
        snd.u8(0).u8(0).u32(0).u32(0);              // fx, OverrideBusId, DirectParentID
        snd.u8(50).u8(0).u8(0).u8(0);               // priority
        snd.zeros(12 * 4).u32(0);                   // Volume/LFE/Pitch/LPF (val/min/max) + ulStateGroupID
        snd.u8(0);                                  // PositioningParams
        snd.u8(0).u8(0).u16(0).u8(0).u8(0).u8(0);   // AdvSettingsParams
        snd.u8(0).u16(0);                           // StateChunk
        snd.u16(0);                                 // InitialRTPC
        snd.u16(1).u16(0).u16(0);                   // Loop, LoopMod.min, LoopMod.max (v<=56)
        return snd;
    };

    const auto make_v135_sound = [](std::uint32_t sound_id, std::uint32_t media_id) {
        BankBuilder snd;
        snd.u32(sound_id).u32(0x00040001).u8(2);  // ulID, Vorbis, StreamType=Streamed
        snd.u32(media_id).u32(0).u8(0);           // sourceID, uInMemoryMediaSize, uSourceBits
        snd.u8(0).u8(0).u8(0).u32(0).u32(0).u8(0);
        snd.u8(0).u8(0).u8(0);
        snd.u8(0).u32(0);
        snd.u8(0).u8(0).u16(0).u8(0).u8(0);
        snd.u8(0).u8(0).u16(0);
        return snd;
    };

    TempDir dir("wq_legacy_linked_media");
    const std::vector<std::uint8_t> riff_wave{'R', 'I', 'F', 'F', 4, 0, 0, 0, 'W', 'A', 'V', 'E'};
    const std::vector<std::uint8_t> plain_ogg{'O', 'g', 'g', 'S', 0, 0, 0, 0, 0, 0, 0, 0};
    write_raw(dir.path / "101.ogg", riff_wave);
    write_raw(dir.path / "102.wav", riff_wave);
    write_raw(dir.path / "103.ogg", plain_ogg);

    // Legacy v46 bank referencing 101 (.ogg RIFF), 102 (.wav RIFF), and 103 (non-RIFF .ogg).
    {
        BankBuilder bkhd;
        bkhd.u32(46).u32(1).u32(0).u32(0);
        BankBuilder hirc;
        hirc.u32(3);
        for (const auto& [sid, mid] : std::array<std::pair<std::uint32_t, std::uint32_t>, 3>{{{1, 101}, {2, 102}, {3, 103}}}) {
            const auto snd = make_v46_sound(sid, mid);
            hirc.u32(0x02).u32(static_cast<std::uint32_t>(snd.data().size()));
            for (const std::uint8_t b : snd.data()) {
                hirc.u8(b);
            }
        }
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);
        const auto bank_path = dir.path / "legacy.bnk";
        write_raw(bank_path, bank.data());

        Workspace ws;
        const InputFile input{bank_path, dir.path, FileKind::Bank, true};
        ws.add(load_inputs(std::span(&input, 1), {}, {}));
        REQUIRE(ws.banks()[0].root->error_count() == 0);

        const std::size_t idx = 0;
        const auto linked = find_linked_files(ws, std::span(&idx, 1), {});
        CHECK(linked.missing == 3);
        CHECK(linked.found == 2);
        REQUIRE(linked.media.size() == 2);
        std::vector<std::string> names;
        for (const auto& item : linked.media) {
            names.push_back(wwiser::path_to_utf8(item.file.filename()));
        }
        std::ranges::sort(names);
        CHECK(names == std::vector<std::string>{"101.ogg", "102.wav"});
    }

    // Modern v135 bank ignores legacy .ogg/.wav files.
    {
        BankBuilder bkhd;
        bkhd.u32(135).u32(2).u32(0).u32(16).u32(0);
        BankBuilder hirc;
        hirc.u32(2);
        for (const auto& [sid, mid] : std::array<std::pair<std::uint32_t, std::uint32_t>, 2>{{{1, 101}, {2, 102}}}) {
            const auto snd = make_v135_sound(sid, mid);
            hirc.u8(0x02).u32(static_cast<std::uint32_t>(snd.data().size()));
            for (const std::uint8_t b : snd.data()) {
                hirc.u8(b);
            }
        }
        BankBuilder bank;
        bank.chunk("BKHD", bkhd).chunk("HIRC", hirc);
        const auto bank_path = dir.path / "modern.bnk";
        write_raw(bank_path, bank.data());

        Workspace ws;
        const InputFile input{bank_path, dir.path, FileKind::Bank, true};
        ws.add(load_inputs(std::span(&input, 1), {}, {}));
        REQUIRE(ws.banks()[0].root->error_count() == 0);

        const std::size_t idx = 0;
        const auto linked = find_linked_files(ws, std::span(&idx, 1), {});
        CHECK(linked.missing == 2);
        CHECK(linked.found == 0);
        CHECK(linked.media.empty());
    }
}
