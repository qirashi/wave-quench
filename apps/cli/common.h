#pragma once

// What the commands of wave-quench-cli share: opening the files, texts
// of the log and of a .wem, encoding settings, progress and saving.

#include "options.h"

#include "core/event_index.h"
#include "core/workspace.h"

#include "audio/batch_convert.h"
#include "audio/sound_format.h"

#include <wwiser/log.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace wq::cli {

struct BundledXorpad {
    std::string name;
    std::filesystem::path file;
};

std::vector<std::filesystem::path> resolve_name_bases(const Options& options);
std::vector<BundledXorpad> bundled_xorpads(const std::filesystem::path& program_folder);
std::filesystem::path resolve_xorpad_by_name(const std::filesystem::path& program_folder, std::string_view query);

void print_log(wwiser::LogLevel level, std::string_view message);

void use_names(wq::Workspace& workspace, const wq::NameSet& names);

// The files next to the new banks with their streamed .wem: opened with
// --linked, else named in a note.
void open_linked(wq::Workspace& workspace, std::span<const std::size_t> banks, bool open,
                 std::vector<wq::LoadFailure>* load_failures = nullptr);

// "A_Car_Hands_SteerAngle [1660413049]  AB_Car.bnk", "... (in ambient.pck)".
std::string hit_line(const wq::EventIndex& index, std::size_t hit);

wq::EventIndex event_index(const std::filesystem::path& folder);

wq::Workspace open_workspace(const Options& options, std::vector<wq::LoadFailure>* load_failures = nullptr);

std::vector<std::uint8_t> read_xorpad(const std::filesystem::path& file);
wq::LoadBatch load_with_xorpad(wq::Workspace& workspace, const Options& options, std::span<const wq::InputFile> files,
                               std::span<const wq::PackedBankInput> packed = {});

// --language: one of the open languages by its name; a note lists them if
// the name isn't one.
void choose_language(wq::Workspace& workspace, const std::string& name);

std::string wem_text(std::span<const std::uint8_t> bytes);

std::string issue_text(const wq::Issue& issue);

// The settings of --format and the encoding options.
wq::audio::EncodeSettings sound_settings(const Options& options);

// Prints "done/total" now and then on one line.
wq::audio::ConvertProgress console_progress();

int save_changes(wq::Workspace& workspace, const Options& options,
                 std::optional<wq::SaveOptions> save_override = std::nullopt);

}  // namespace wq::cli
