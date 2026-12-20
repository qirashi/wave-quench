#include "core/files.h"
#include "core/mod_project.h"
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
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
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
