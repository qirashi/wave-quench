#pragma once

#include "core/media_reader.h"
#include "core/workspace.h"
#include "core/bank_view.h"
#include "core/blend.h"
#include "core/decision_tree.h"
#include "core/effects.h"
#include "core/modulators.h"
#include "core/music.h"
#include "core/plugin_layouts.h"
#include "core/rtpc.h"
#include "core/states.h"
#include "i18n/texts.h"
#include "project/project_export.h"
#include "project/project_model.h"
#include "project/project_object.h"
#include "project/property_rules.h"

#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// Builds the work units of a project from the open banks (internal to
// project_export.cpp). Three passes: collect what the banks contain, give
// every exported object a name and a GUID, then make the project objects with
// references between them.

namespace wq::project {

using i18n::Text;

// The id of a HIRC object, 0 if it has none.
inline std::int64_t id_of(const wwiser::Object& obj) {
    return wwiser::Hierarchy::id(obj).value_or(0);
}

// Shorthands for ProjectObject::set of a property of that type.
inline void set_flag(ProjectObject& out, std::string name, bool value, bool linked = false) {
    out.set(std::move(name), PropType::Bool, value, linked);
}
inline void set_int(ProjectObject& out, std::string name, PropType type, std::int64_t value, bool linked = false) {
    out.set(std::move(name), type, value, linked);
}
inline void set_real(ProjectObject& out, std::string name, double value, bool linked = false) {
    out.set(std::move(name), PropType::Real64, value, linked);
}
// A random offset (Randomizer) of a property; a missing property gets `value`.
void set_random(ProjectObject& out, const std::string& name, PropType type, PropValue value, double min, double max);

// Subfields of a bit field ("uBitsPositioning/ePannerType").
inline NodeView bit_fields(const NodeView& owner, std::string_view field, int nth = 0) {
    return NodeView(owner.field(field, nth));
}

// CAkMusicTrack, CAkMusicSegment, CAkMusicRanSeqCntr, CAkMusicSwitchCntr.
bool is_music_type(std::string_view type);

// Max distance of an attenuation: the largest X of its curves (initial values
// of the CAkAttenuation); 0 if it has no points.
double attenuation_radius(const NodeView& attenuation_initial);
std::vector<ObsOccCurve> environment_curves(const NodeView& initial);

// Name and place of an object in the project, known before it is built.
struct Identity {
    std::string name;
    Guid id;
    Guid work_unit;

    ObjectRef ref() const { return {name, id, work_unit}; }
};

// A state or switch group and the values the banks use.
struct SyncGroup {
    std::int64_t id = 0;
    std::vector<std::int64_t> values;  // in order of first use
    std::optional<double> default_transition;  // seconds, states only
    struct Transition {
        std::int64_t from = 0;
        std::int64_t to = 0;
        double seconds = 0;
    };
    std::vector<Transition> transitions;
    std::optional<SwitchOnParameter> on_parameter;  // a switch group driven by a game parameter

    void add_value(std::int64_t value);
};

struct GameParam {
    std::int64_t id = 0;
    std::optional<double> initial;
    std::int64_t ramp = 0;  // AkTransitionRampingType: 0 none, 1 slew rate, 2 filter
    double ramp_up = 0;
    double ramp_down = 0;
    std::int64_t builtin = 0;
    double min = 0;
    double max = 0;
    bool has_range = false;  // min/max seen in RTPC curves

    void include(double x);
};

// The project property a parameter of an RTPC or a state drives: by its name
// in the bank's tables for objects, by the plugin's property id for effects.
// The exported object an audio node id of a decision tree plays.
using TargetResolver = std::function<std::optional<ObjectRef>(std::int64_t audio_node)>;
using PropertyResolver = std::function<std::optional<ParameterProperty>(std::int64_t id, std::string_view name)>;

// The authoring tool refuses some characters in names.
std::string clean_name(std::string_view name);

// Names that must differ from each other (case-insensitive): siblings, or
// every object of a kind whose ID is the hash of its name.
class NameScope {
public:
    // `name`, or "name_<id>" if it is taken.
    std::string take(std::string_view name, std::int64_t id);

private:
    std::unordered_set<std::string> used_;
};

// A voice in one language: the .wem its copy in that language's bank plays.
struct VoiceSource {
    std::string language;
    std::int64_t media_id = 0;
    double volume_offset = 0;  // make-up gain of the source (dB)
};

// One AudioFileSource of a sound.
struct SourceSpec {
    std::int64_t sound_id = 0;
    std::int64_t media_id = 0;
    std::string language;
    std::string bank_folder;  // folder of the WAV in Originals
    double volume_offset = 0;
    bool music = false;  // a source of a music track (one of several)
    std::size_t copy = 0;  // another source of a track with the same .wem
};

class ProjectBuilder {
public:
    ProjectBuilder(const Workspace& workspace, const MediaReader& media, const ProjectExportOptions& options,
                   ProjectExportReport& report);

    ProjectModel build();

private:
    // ------------------------------------------------------- collect (builder.cpp)
    void collect();
    void collect_object(const wwiser::Object& obj);
    void collect_global_settings(const wwiser::Root& bank);
    void collect_env_settings(const wwiser::Root& bank);
    void collect_state_chunk(const NodeView& chunk);
    void collect_rtpcs(const NodeView& initial_rtpc);
    void collect_blend_tracks(const NodeView& initial);
    void collect_switch_container(const NodeView& values);
    void collect_effect(const wwiser::Object& fx);
    // Each object once: from the first bank that has it.
    void for_each_canonical(const std::function<void(const wwiser::Object&)>& visit) const;
    void collect_music(std::string_view type, const NodeView& initial);
    void collect_action(const wwiser::Object& action);
    void collect_bus_use(std::int64_t id);
    void collect_named_group_values();
    SyncGroup& state_group(std::int64_t id);
    SyncGroup& switch_group(std::int64_t id);
    GameParam& game_param(std::int64_t id);

    // ------------------------------------------------------- names (builder.cpp)
    // A known name that hashes to `id`; else a made-up one with the same
    // hash ("id_xxxxxxx_<id>"), counted as unnamed.
    std::string hashed_name(std::int64_t id);
    // Any known name of a HIRC object, else its id.
    std::string object_name(std::int64_t id) const;
    std::string plugin_label(std::int64_t id) const;
    std::string language_name(const wwiser::Root& bank) const;
    std::string media_language(const MediaLocation& location) const;

    // ------------------------------------------------------- audio objects (builder_audio.cpp)
    void assign_audio_identities();
    void rank_blend_children();
    void build_actor_mixer();
    ProjectObject audio_object(const wwiser::Object& obj, int depth,
                               const std::optional<ObjectRef>& inherited_bus = std::nullopt);
    // `rtpcs`: of the object; the ones on the 2D panner go to its Panner.
    void apply_node_base(const NodeView& base, const std::vector<Rtpc>& rtpcs, ProjectObject& out, std::int64_t id);
    // `params`: the NodeInitialParams with the 2D panner position (PAN_LR, PAN_FR).
    void apply_positioning(const NodeView& positioning, const NodeView& params, const std::vector<Rtpc>& rtpcs,
                           ProjectObject& out, std::int64_t id);
    // Bank path points are project points (within ±100) times the radius of
    // the object's attenuation / 100 (a parent's only while the positioning is inherited).
    double path_scale(std::int64_t id) const;
    void apply_aux(const NodeView& aux, ProjectObject& out);
    void apply_advanced(const NodeView& advanced, ProjectObject& out);
    void apply_props(const NodeView& params, ProjectObject& out, PropOwner owner, bool is_sound);
    void apply_sound(const wwiser::Object& obj, const NodeView& initial, ProjectObject& out);
    void apply_random_sequence(std::int64_t id, const NodeView& initial, ProjectObject& out);
    void apply_switch(std::int64_t id, const NodeView& initial, ProjectObject& out);
    void add_source(ProjectObject& sound, const SourceSpec& spec);
    // Conversion and streaming of a sound or music track from its first source.
    void apply_media_settings(const wwiser::MediaRef& source, ProjectObject& out);
    void add_active_sources(ProjectObject& sound);
    void add_plugin_source(const NodeView& initial, ProjectObject& sound);
    void collect_voices();
    void add_voice(std::int64_t sound_id, const VoiceSource& voice, const std::string& fallback);
    // Languages of the banks and packages holding the .wem; else `fallback`.
    std::vector<std::string> voice_languages(std::int64_t media_id, const std::string& fallback) const;
    std::optional<std::int64_t> prefetch_ms(const NodeView& source, std::int64_t media_id) const;
    // Length of the WAV written for a .wem (its samples), when the header says it.
    std::optional<double> media_duration_ms(std::int64_t media_id) const;
    std::optional<ObjectRef> audio_ref(std::int64_t id) const;
    // `child` if it is a child of `parent` in the exported tree: the authoring tool
    // refuses a project whose playlists or switch assignments name others.
    std::optional<ObjectRef> child_ref(std::int64_t parent, std::int64_t child) const;
    std::optional<ObjectRef> event_ref(std::int64_t id) const;

    // ------------------------------------------------------- interactive music (builder_music.cpp)
    void apply_music(const wwiser::Object& obj, const NodeView& initial, ProjectObject& out);
    // Tempo, time signature and grid of a segment or a container.
    void apply_music_meter(std::int64_t id, const NodeView& initial, ProjectObject& out);
    void apply_music_track(const wwiser::Object& obj, const NodeView& initial, ProjectObject& out);
    void apply_music_segment(const NodeView& initial, ProjectObject& out);
    void apply_music_playlist(std::int64_t id, const NodeView& initial, ProjectObject& out);
    void apply_music_switch(std::int64_t id, const NodeView& initial, ProjectObject& out);
    // <ArgumentList> and <EntryList> of a music switch container or a dialogue
    // event from its decision tree; `owner` names it in the notes.
    void apply_decision_tree(const DecisionTree& tree, const TargetResolver& target_of, Text owner,
                             ProjectObject& out);
    void collect_decision_tree(const DecisionTree& tree);
    void apply_stingers(const NodeView& initial, ProjectObject& out);
    // The group, the switch of each sub-track and the transition of a switch track.
    void apply_track_switch(const TrackSwitch& switching, std::vector<ProjectObject>& sequences, ProjectObject& out);
    std::optional<ObjectRef> sync_ref(std::int64_t group, std::int64_t value, bool state) const;
    // The transition rules of a container (none on tracks) in a root folder.
    void apply_transitions(std::int64_t id, const NodeView& initial, ProjectObject& out);
    ProjectObject transition_object(std::int64_t container, const TransitionRule& rule, std::size_t index);
    // A rule with the parameters of a switch track's changes (TransParams).
    ProjectObject track_transition(std::int64_t track, const TrackSwitch& switching);
    std::optional<ProjectObject> playlist_object(std::int64_t container, const PlaylistItem& item, int depth);
    // Name of a custom cue by its hash, from the segments of the banks; empty if unknown.
    std::string cue_name(std::int64_t hash);

    // ------------------------------------------------------- events (builder_events.cpp)
    void assign_event_identities();
    void build_events();
    // Dialogue events: their decision tree names the audio objects they play.
    void build_dialogue_events();
    std::optional<ObjectRef> dialogue_ref(std::int64_t id) const;
    std::optional<ProjectObject> action_object(const wwiser::Object& action);
    void apply_action_target(const wwiser::Object& action, std::int64_t kind, ProjectObject& out);
    void apply_action_params(const NodeView& initial, std::int64_t kind, ProjectObject& out);
    void apply_action_ranges(const NodeView& initial, ProjectObject& out);
    void apply_action_exceptions(const NodeView& initial, std::int64_t action_id, ProjectObject& out);
    void build_soundbanks();
    std::vector<std::int64_t> bank_inclusions(const wwiser::Root& bank, std::vector<std::int64_t>& events) const;

    // ------------------------------------------------------- RTPC curves (builder_rtpc.cpp)
    // RTPCs of an audio object or bus on its properties.
    void apply_rtpcs(const NodeView& initial_rtpc, ProjectObject& out);
    void apply_rtpcs(const std::vector<Rtpc>& rtpcs, ProjectObject& out, const PropertyResolver& resolve);
    // The control input of an RTPC; notes why when there is none.
    std::optional<ObjectRef> rtpc_control(const Rtpc& rtpc, Text what);
    void apply_states(const NodeView& chunk, ProjectObject& out);
    void apply_states(const StateChunk& states, ProjectObject& out, const PropertyResolver& resolve);
    ProjectObject custom_state(const StateAssignment& state, std::string_view key,
                             const std::vector<StateProperty>& listed, const PropertyResolver& resolve);
    void apply_blend_tracks(std::int64_t id, const NodeView& initial, ProjectObject& out);
    ProjectObject blend_track(std::int64_t container, const BlendTrack& track);
    XmlElement rtpc_xml(const Rtpc& rtpc, const ObjectRef& control, std::int64_t flags, const std::string& key,
                        std::size_t index) const;

    // ------------------------------------------------------- effects, modulators (builder_effects.cpp)
    void assign_effect_identities();
    void build_effects();
    void build_modulators();
    // The Effect object of a ShareSet or a custom effect; nullopt (with a
    // note) when its plugin's parameters aren't known.
    std::optional<ProjectObject> effect_object(std::int64_t id);
    bool add_convolution_source(const Effect& effect, ProjectObject& out);
    // Properties (those not at their default), RTPCs and states of a plugin:
    // an effect or the source plugin of a sound.
    void apply_plugin_values(const Effect& effect, const PluginLayout& plugin, const std::vector<PluginValue>& values,
                             ProjectObject& out);
    // Effect slots of "NodeInitialFxParams" / "BusInitialFxParams".
    void apply_effects(const NodeView& fx_params, ProjectObject& out, const Identity* bus = nullptr);
    void apply_ducks(const NodeView& bus_initial, ProjectObject& out);
    std::optional<ObjectRef> effect_ref(std::int64_t id) const;
    std::optional<ObjectRef> modulator_ref(std::int64_t id) const;

    // ------------------------------------------------------- mixing, game syncs (builder_mixing.cpp)
    void assign_mixing_identities();
    void build_busses();
    ProjectObject bus_object(const wwiser::Object& bus, int depth);
    void apply_bus_settings(const NodeView& initial, ProjectObject& out);
    void build_attenuations();
    void build_game_syncs();
    void build_acoustic_textures();
    void apply_switch_on_parameter(const SyncGroup& group, ProjectObject& out);
    void build_conversions();
    void build_audio_devices();
    std::optional<ObjectRef> bus_ref(std::int64_t id) const;
    std::optional<ObjectRef> attenuation_ref(std::int64_t id) const;
    std::optional<ObjectRef> state_ref(std::int64_t group, std::int64_t value) const;
    std::optional<ObjectRef> switch_ref(std::int64_t group, std::int64_t value) const;
    std::optional<ObjectRef> group_ref(std::int64_t id, bool states) const;
    std::optional<ObjectRef> game_param_ref(std::int64_t id) const;
    std::optional<ObjectRef> trigger_ref(std::int64_t id) const;
    std::optional<ObjectRef> conversion_ref(std::int64_t codec) const;

    // A note of the report in the language of the export.
    template <class... Args>
    void note(Text key, const Args&... args) {
        note(i18n::format(options_.language, key, args...));
    }
    void note(const std::string& text);
    // A text in the language of the export, for an argument of a note.
    std::string_view localized(Text key) const { return i18n::text(options_.language, key); }
    std::vector<std::string_view> report_folders(const Category& category, std::int64_t id,
                                                 std::string_view name) const;
    Guid report_work_unit_id(const Category& category, const std::string& fallback, std::int64_t id,
                             std::string_view name);
    WorkUnit& report_work_unit(const Category& category, const std::string& fallback, std::int64_t id,
                               std::string_view name);
    void add_report_object(WorkUnit& unit, std::int64_t id, ProjectObject object) const;
    WorkUnit& work_unit(const Category& category, const std::string& name);

    const Workspace& workspace_;
    const MediaReader& media_;
    mutable MediaReader::StreamCache media_cache_;
    const ProjectExportOptions& options_;
    ProjectExportReport& report_;
    ProjectModel model_;

    // Collected: canonical objects by id, in bank order.
    std::vector<const wwiser::Object*> audio_objects_;
    std::vector<const wwiser::Object*> events_;
    std::vector<const wwiser::Object*> dialogue_events_;
    std::vector<const wwiser::Object*> busses_;
    std::vector<const wwiser::Object*> attenuations_;
    std::vector<const wwiser::Object*> devices_;
    std::unordered_map<std::int64_t, Effect> effects_;  // ShareSets and custom effects by id
    std::unordered_map<std::int64_t, std::vector<PluginValue>> effect_values_;
    std::vector<std::int64_t> sharesets_;               // in bank order
    std::vector<Modulator> modulators_;
    std::map<std::int64_t, SyncGroup> state_groups_;
    std::map<std::int64_t, SyncGroup> switch_groups_;
    std::map<std::int64_t, GameParam> game_params_;
    std::set<std::int64_t> triggers_;  // of stingers and trigger actions
    std::set<std::int64_t> codecs_;
    std::unordered_set<std::int64_t> audio_ids_;

    // Tree of the audio objects: parent by DirectParentID when it is exported.
    std::unordered_map<std::int64_t, std::int64_t> parent_;
    std::unordered_map<std::int64_t, std::vector<std::int64_t>> children_;
    std::unordered_map<std::int64_t, std::uint16_t> blend_ranks_;  // children of blend tracks: GUID order

    // Identities by bank id.
    std::unordered_map<std::int64_t, Identity> audio_;
    std::unordered_map<std::int64_t, Identity> events_ids_;
    std::unordered_map<std::int64_t, Identity> dialogue_ids_;
    std::unordered_map<std::int64_t, Identity> busses_ids_;
    std::unordered_map<std::int64_t, Identity> attenuation_ids_;
    std::unordered_map<std::int64_t, Identity> state_group_ids_;
    std::unordered_map<std::int64_t, Identity> switch_group_ids_;
    std::map<std::pair<std::int64_t, std::int64_t>, Identity> state_ids_;   // (group, state)
    std::map<std::pair<std::int64_t, std::int64_t>, Identity> switch_ids_;  // (group, switch)
    std::unordered_map<std::int64_t, Identity> game_param_ids_;
    std::unordered_map<std::int64_t, Identity> trigger_ids_;
    std::unordered_map<std::int64_t, Identity> conversion_ids_;  // by codec
    std::unordered_map<std::int64_t, Identity> device_ids_;
    std::unordered_map<std::int64_t, Identity> effect_ids_;  // ShareSets
    std::unordered_map<std::int64_t, Identity> modulator_ids_;
    std::unordered_set<std::int64_t> written_customs_;  // custom effects keep their ShortID once
    std::optional<Identity> system_device_;  // used when a bus names no known device
    std::optional<Identity> master_bus_;  // output of the top-level audio objects
    std::vector<std::int64_t> missing_busses_;  // used by the banks but not loaded: placeholders
    wwiser::fnv::HashNameFinder hash_names_;

    std::unordered_map<std::int64_t, std::string> cue_names_;       // custom cues of segments by hash
    std::unordered_map<std::int64_t, double> weights_;              // random container children
    std::unordered_map<std::int64_t, std::string> media_folder_;    // .wem -> bank folder in Originals
    std::map<std::pair<std::int64_t, std::string>, std::size_t> audio_jobs_;
    std::unordered_set<std::string> audio_paths_;
    std::unordered_map<std::int64_t, std::string> convolution_banks_;
    std::unordered_map<std::string, std::vector<ObjectRef>> convolution_bus_inclusions_;

    std::map<std::string, std::size_t> notes_;
    std::unordered_map<std::int64_t, std::vector<VoiceSource>> voices_;  // sound id -> one per language
};

}  // namespace wq::project
