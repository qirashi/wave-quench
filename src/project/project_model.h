#pragma once

#include "audio/pcm.h"
#include "core/changes.h"
#include "core/rtpc.h"
#include "project/guid.h"
#include "project/project_export.h"
#include "project/project_object.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// What the builder makes and the writer saves: work units and audio files.

namespace wq::project {

// The fixed category folders of Wwise projects and the element that holds the
// work unit in their .wwu files.
struct Category {
    std::string_view folder;
    std::string_view section;
};

inline constexpr Category kActorMixer{"Actor-Mixer Hierarchy", "AudioObjects"};
inline constexpr Category kAttenuations{"Attenuations", "Attenuations"};
inline constexpr Category kAudioDevices{"Audio Devices", "AudioDevices"};
inline constexpr Category kBusses{"Busses", "Busses"};
inline constexpr Category kContainers{"Containers", "Containers"};
inline constexpr Category kControlSurfaces{"Control Surface Sessions", "ControlSurfaceSessions"};
inline constexpr Category kConversions{"Conversion Settings", "Conversions"};
inline constexpr Category kDevices{"Devices", "Devices"};
inline constexpr Category kDynamicDialogue{"Dynamic Dialogue", "DynamicDialogue"};
inline constexpr Category kEffects{"Effects", "Effects"};
inline constexpr Category kEvents{"Events", "Events"};
inline constexpr Category kGameParameters{"Game Parameters", "GameParameters"};
inline constexpr Category kInteractiveMusic{"Interactive Music Hierarchy", "InteractiveMusic"};
inline constexpr Category kMasterMixer{"Master-Mixer Hierarchy", "Busses"};
inline constexpr Category kMetadata{"Metadata", "Metadatas"};
inline constexpr Category kMixingSessions{"Mixing Sessions", "MixingSessions"};
inline constexpr Category kModulators{"Modulators", "Modulators"};
inline constexpr Category kPresets{"Presets", "Presets"};
inline constexpr Category kQueries{"Queries", "Queries"};
inline constexpr Category kSidechainMixes{"Sidechain Mixes", "SidechainMixes"};
inline constexpr Category kSoundBanks{"SoundBanks", "SoundBanks"};
inline constexpr Category kSoundcaster{"Soundcaster Sessions", "SoundcasterSessions"};
inline constexpr Category kStates{"States", "States"};
inline constexpr Category kSwitches{"Switches", "Switches"};
inline constexpr Category kTriggers{"Triggers", "Triggers"};
inline constexpr Category kVirtualAcoustics{"Virtual Acoustics", "VirtualAcoustics"};

inline constexpr Category kAllCategories[] = {
    kActorMixer, kAttenuations, kAudioDevices, kControlSurfaces, kConversions, kDynamicDialogue, kEffects,
    kEvents, kGameParameters, kInteractiveMusic, kMasterMixer, kMixingSessions, kModulators, kPresets,
    kQueries, kSoundBanks, kSoundcaster, kStates, kSwitches, kTriggers, kVirtualAcoustics,
};

inline constexpr Category kUnifiedCategories[] = {
    kAttenuations,   kBusses,          kContainers,    kControlSurfaces, kConversions, kDevices,
    kDynamicDialogue, kEffects,        kEvents,        kGameParameters,  kMetadata,    kMixingSessions,
    kModulators,     kPresets,         kQueries,       kSidechainMixes,  kSoundBanks,  kSoundcaster,
    kStates,         kSwitches,        kTriggers,      kVirtualAcoustics,
};

constexpr const Category& audio_category(ProjectVersion version, bool music) noexcept {
    if (has_unified_schema(version)) {
        return kContainers;
    }
    return music ? kInteractiveMusic : kActorMixer;
}

constexpr const Category& busses_category(ProjectVersion version) noexcept {
    return has_unified_schema(version) ? kBusses : kMasterMixer;
}

constexpr const Category& devices_category(ProjectVersion version) noexcept {
    return has_unified_schema(version) ? kDevices : kAudioDevices;
}

inline constexpr std::string_view kDefaultWorkUnit = "Default Work Unit";

struct WorkUnit {
    Category category;
    std::string name;  // file name without .wwu
    Guid id;
    std::vector<ProjectObject> objects;
};

// The GUID of a work unit, also used by references to its objects.
Guid work_unit_id(const Category& category, std::string_view name);

// A WAV to write for an AudioFileSource or a PluginMediaSource.
struct AudioFileJob {
    std::int64_t media_id = 0;
    std::filesystem::path relative;  // below Originals
    // The loaded copy to decode: of that language, whole rather than the
    // prefetched start. None: a silent WAV is written in its place.
    std::optional<MediaLocation> copy;
    std::optional<audio::Pcm> recovered;  // decoded plugin media
};

struct ProjectModel {
    std::string name;
    std::filesystem::path originals;  // path written to the project, if shared
    std::vector<WorkUnit> work_units;
    std::vector<AudioFileJob> audio;
    std::vector<std::string> languages;  // voice languages, the first is the default
    Guid default_conversion;
    std::optional<bool> maximum_filter_accumulation;
    std::vector<ObsOccCurve> obs_occ_curves;  // of Init.bnk; the ones it lacks get defaults
    std::vector<std::uint8_t> xorpad;         // non-empty to encrypt generated SoundBank headers
};

}  // namespace wq::project
