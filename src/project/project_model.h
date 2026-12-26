#pragma once

#include "audio/pcm.h"
#include "core/changes.h"
#include "core/rtpc.h"
#include "project/guid.h"
#include "project/project_object.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// What the builder makes and the writer saves: work units and audio files.

namespace wq::project {

// The fixed category folders of a 2019.2 project and the element
// that holds the work unit in their .wwu files.
struct Category {
    std::string_view folder;
    std::string_view section;
};

inline constexpr Category kActorMixer{"Actor-Mixer Hierarchy", "AudioObjects"};
inline constexpr Category kAttenuations{"Attenuations", "Attenuations"};
inline constexpr Category kAudioDevices{"Audio Devices", "AudioDevices"};
inline constexpr Category kControlSurfaces{"Control Surface Sessions", "ControlSurfaceSessions"};
inline constexpr Category kConversions{"Conversion Settings", "Conversions"};
inline constexpr Category kDynamicDialogue{"Dynamic Dialogue", "DynamicDialogue"};
inline constexpr Category kEffects{"Effects", "Effects"};
inline constexpr Category kEvents{"Events", "Events"};
inline constexpr Category kGameParameters{"Game Parameters", "GameParameters"};
inline constexpr Category kInteractiveMusic{"Interactive Music Hierarchy", "InteractiveMusic"};
inline constexpr Category kMasterMixer{"Master-Mixer Hierarchy", "Busses"};
inline constexpr Category kMixingSessions{"Mixing Sessions", "MixingSessions"};
inline constexpr Category kModulators{"Modulators", "Modulators"};
inline constexpr Category kPresets{"Presets", "Presets"};
inline constexpr Category kQueries{"Queries", "Queries"};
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
