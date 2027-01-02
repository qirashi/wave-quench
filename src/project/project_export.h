#pragma once

#include "i18n/language.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Turns the open banks and packages into a Wwise project: work units with the
// objects of the banks, the game syncs and
// busses of Init.bnk, one SoundBank per bank, and the audio as WAV in
// Originals. Objects keep their IDs where the project allows it (ShortID of
// sounds, containers, actions, attenuations; media IDs). Events, busses,
// game syncs and banks get their ID from their name, so without a known
// name they get a new ID when the project is built.

namespace wq {
class Workspace;
}

namespace wq::project {

enum class ProjectVersion : std::uint8_t {
    Wwise2019_2,
    Wwise2021_1,
    Wwise2023_1,
    Wwise2024_1,
    Wwise2025_1,
};

constexpr std::uint32_t target_bank_version(ProjectVersion version) noexcept {
    switch (version) {
        case ProjectVersion::Wwise2019_2: return 135;
        case ProjectVersion::Wwise2021_1: return 140;
        case ProjectVersion::Wwise2023_1: return 150;
        case ProjectVersion::Wwise2024_1: return 154;
        case ProjectVersion::Wwise2025_1: return 172;
    }
    return 135;
}

constexpr bool has_metadata_category(ProjectVersion version) noexcept {
    return version >= ProjectVersion::Wwise2021_1;
}

constexpr bool has_music_object_lists(ProjectVersion version) noexcept {
    return version >= ProjectVersion::Wwise2021_1;
}

constexpr bool has_modern_schema(ProjectVersion version) noexcept {
    return version >= ProjectVersion::Wwise2023_1;
}

constexpr bool has_unified_schema(ProjectVersion version) noexcept {
    return version >= ProjectVersion::Wwise2025_1;
}

std::span<const ProjectVersion> project_versions();
std::string_view version_name(ProjectVersion version);  // "2019.2"
std::optional<ProjectVersion> project_version(std::string_view name);

struct ProjectExportOptions {
    std::filesystem::path folder;  // the project folder, created if missing
    std::filesystem::path originals;  // optional shared Originals folder
    ProjectVersion version = ProjectVersion::Wwise2019_2;
    std::string name;              // of the .wproj; the folder name if empty
    bool write_audio = true;       // decode every .wem to Originals
    bool use_object_paths = false;  // object hierarchy from the Wwise reports
    bool use_source_paths = false;  // WAV ShortName from report JSON for a standalone project
    bool encrypt_banks = true;  // copy xorpad.bin and add a post-generation encryption step when banks use a key
    double vorbis_quality = 4;     // QualityFactor of the Vorbis conversion
    i18n::Language language = i18n::Language::English;  // of the notes, stages and errors
};

struct ProjectExportReport {
    std::filesystem::path project_file;
    std::size_t work_units = 0;
    std::size_t sounds = 0;
    std::size_t containers = 0;  // actor-mixers too
    std::size_t events = 0;
    std::size_t dialogue_events = 0;
    std::size_t actions = 0;
    std::size_t busses = 0;
    std::size_t attenuations = 0;
    std::size_t rtpcs = 0;            // RTPC curves on objects and busses
    std::size_t blend_tracks = 0;     // tracks of blend containers
    std::size_t state_objects = 0;    // objects and busses with properties by state
    std::size_t effects = 0;          // ShareSets and custom effects
    std::size_t ducks = 0;            // busses turned down by other busses
    std::size_t modulators = 0;
    std::size_t paths = 0;            // objects with 3D position automation
    std::size_t music = 0;            // music tracks, segments, playlist and switch containers
    std::size_t game_parameters = 0;
    std::size_t state_groups = 0;
    std::size_t switch_groups = 0;
    std::size_t triggers = 0;
    std::size_t soundbanks = 0;
    std::size_t audio_files = 0;
    std::size_t reused_audio_files = 0;
    std::size_t silent_files = 0;     // .wem not found: a silent WAV in its place
    std::size_t partial_files = 0;    // only the prefetched start was loaded
    std::size_t unnamed_hashed = 0;   // events, game syncs... named by their ID
    // What could not be exported as is, one line per kind, with counts.
    std::vector<std::string> notes;
};

// done/total of the current stage ("Objects", "Audio" in the language of the export).
using ExportProgress = std::function<void(std::string_view stage, std::size_t done, std::size_t total)>;

// Throws std::runtime_error with the reason if the project can't be written.
ProjectExportReport export_project(const Workspace& workspace, const ProjectExportOptions& options,
                                   const ExportProgress& progress = {});

// Extracts the WAVs referenced by a project export into an existing Originals folder.
ProjectExportReport extract_originals(const Workspace& workspace, const std::filesystem::path& originals,
                                      i18n::Language language, const ExportProgress& progress = {});

}  // namespace wq::project
