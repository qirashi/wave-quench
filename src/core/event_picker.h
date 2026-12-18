#pragma once

// The walk behind pick_sound (event_pick.h): what an event or a container
// plays, picked as the game would. Internal to event_pick*.cpp.

#include "core/event_pick.h"

#include "core/bank_view.h"
#include "core/blend.h"
#include "core/decision_tree.h"
#include "core/music.h"
#include "core/rtpc.h"
#include "core/states.h"
#include "core/variants.h"

#include <wwiser/hierarchy.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wq::pick_detail {

constexpr int kMaxDepth = 40;       // a broken bank may loop
constexpr double kMaxSeconds = 60;  // continuous containers stop here
constexpr std::size_t kMaxVoices = 256;
constexpr int kMusicRounds = 3;          // of an endless playlist item: the 2nd repeats, the 3rd leads into it
constexpr int kInfiniteRounds = 2;       // rounds of an endless continuous container: the 2nd repeats
constexpr double kMaxLoopEnd = 170;      // seconds; the mix stops at 180
constexpr double kMaxPlaylistSeconds = kMaxLoopEnd;  // a music playlist adds no segments after it
constexpr double kTimeTolerance = 1e-3;  // of a play: the .wem and the bank differ in the last ms
constexpr double kUnknownLength = 1.0;   // seconds, a .wem without a length in its header
constexpr double kSilenceDb = -200;

struct ScheduledAction {
    const wwiser::Object* action = nullptr;
    double at = 0;
};

struct PausedVoice {
    Voice voice;
    double paused_at = 0;
};

// AkGroupType of a Switch container.
constexpr std::int64_t kStateGroup = 1;
// AkValueMeaning of SetGameParameter.
constexpr std::int64_t kValueDefault = 0;
constexpr std::int64_t kValueOffset = 2;

// AkTransitionMode of a continuous Random/Sequence.
constexpr std::int64_t kCrossfadeAmp = 1;
constexpr std::int64_t kCrossfadePower = 2;
constexpr std::int64_t kDelay = 3;
constexpr std::int64_t kTriggerRate = 5;

struct Item {
    std::int64_t id = 0;
    double weight = 1;
};

// A segment laid in the mix: where its 0 ms is, its cues and grid, and the
// voices of its tracks (indices into Pick::voices).
struct SegmentPlay {
    const wwiser::Object* segment = nullptr;
    double start = 0;
    MusicSegmentInfo info;
    MusicMeter meter;
    std::size_t first_voice = 0;
    std::size_t end_voice = 0;
    bool stinger = false;  // over the music, not part of it
    const wwiser::Object* playlist = nullptr;
    std::int64_t playlist_item = 0;

    double entry() const { return start + entry_cue_ms(info) / 1000.0; }
    double exit() const { return start + exit_cue_ms(info) / 1000.0; }
};

// How the next segment laid starts: one of its cues on `time` (a
// transition or a stinger), with the fade-in of the destination.
struct SegmentEntry {
    double time = 0;
    std::int64_t entry_type = 0;  // AkEntryType
    std::int64_t cue_filter = 0;
    double same_time = 0;  // SameTime: seconds the source played after its entry cue
    bool pre_entry = true;
    MusicFade fade_in;
    std::int64_t playlist_item = 0;
};

// Where the music leaves its source: the voices that stop there, and whether
// those of the segment playing go on after its exit cue.
struct MusicExit {
    double time = 0;
    std::size_t first_voice = 0;
    std::size_t end_voice = 0;
    bool post_exit = false;
    MusicFade fade_out;
};

// Segments of a music playlist being laid out.
struct PlaylistRun {
    double start = 0;                     // of the playlist
    std::optional<std::size_t> previous{};  // in the segments laid: the last one of the playlist
    std::optional<double> end{};            // of the last voice
    std::size_t played = 0;
    bool stopped = false;  // an endless item is laid: nothing after it plays
    std::vector<const PlaylistItem*> jump_path{};  // from the selected item up to the root, consumed from the back
};

std::vector<std::int64_t> child_ids(const wwiser::Hierarchy& hierarchy, const wwiser::Object& parent);

// Changes to a voice already laid, at seconds of the mix. A voice silent
// all along ends where it starts; drop_silent_voices takes it out.
void start_voice_at(Voice& voice, double time);  // heard from `time` on
void end_voice_at(Voice& voice, double time);    // stops at `time`, if it plays then
// Fades to silence from `begin` over `seconds` and stops there.
void fade_voice_out(Voice& voice, double begin, double seconds, CurveShape shape);
// Silent before `begin`, fades in over `seconds`.
void fade_voice_in(Voice& voice, double begin, double seconds, CurveShape shape);
bool silent(const Voice& voice);
// Plays of the voice whose rounds reach `seconds` from the start of its
// first play; may be less than one.
int plays_to(const Voice& voice, double seconds);

// A switch or state group takes another value while the pick plays.
struct GroupChange {
    double at = 0;
    std::optional<std::int64_t> from;
    std::optional<std::int64_t> to;
};

// A child of a Switch container that plays, and its voices.
struct SwitchChildPlay {
    std::int64_t node = 0;
    std::size_t first_voice = 0;
    std::size_t end_voice = 0;
};

// A value a state gives a voice from `at` on (dB or cents), reached over
// `ramp` seconds.
struct StateStep {
    double at = 0;
    double value = 0;
    double ramp = 0;
};

// The property a state step is of: "Volume", "Pitch"...
using ParamTest = bool (*)(std::string_view param);

class Picker {
public:
    Picker(const wwiser::Hierarchy& hierarchy, const GameValues& game, const MediaLength& media_length,
           PickMemory& memory, std::span<const GameChange> history)
        : hierarchy_(hierarchy), game_(game), media_length_(media_length), memory_(memory), history_(history) {}

    Pick run(const wwiser::Object& start);

private:
    std::optional<double> walk(const wwiser::Object& object, int depth, double at);
    static std::optional<double> later(std::optional<double> a, std::optional<double> b);
    double uniform(double min, double max);
    std::optional<double> run_action(const wwiser::Object& action, int depth, double at);
    std::vector<ScheduledAction> schedule_actions(const wwiser::Object& event, double at);
    double sample_action_delay(const wwiser::Object& action);
    void control_action(const wwiser::Object& action, double at);
    bool action_targets_voice(const wwiser::Object& action, const Voice& voice) const;
    double seek_position(const Voice& voice, double requested, bool nearest_marker) const;
    bool set_value(const wwiser::Object& action, double at);
    void update_playing_state(std::int64_t group, double at, std::optional<std::int64_t> before,
                              std::optional<std::int64_t> after);
    void update_playing_parameter(std::int64_t id, double at, double before, double after);
    void apply_parameter_change(Voice& voice, std::int64_t id, double at, double before, double after);
    double default_parameter(std::int64_t id) const;
    double parameter(std::int64_t id) const;
    double use_parameter(std::int64_t id, const Curve& curve);
    std::optional<std::int64_t> value_in(const GameValues& values, bool state, std::int64_t id) const;
    std::optional<std::int64_t> group_value(bool state, std::int64_t id) const;
    std::optional<std::int64_t> use_group(bool state, std::int64_t id, const std::vector<GroupUse::Value>& values);
    bool follows_changes() const { return !history_.empty(); }
    std::optional<std::int64_t> start_value(bool state, std::int64_t id) const;
    std::optional<std::int64_t> group_value_at(bool state, std::int64_t id, double time) const;
    std::vector<GroupChange> group_changes(bool state, std::int64_t id, double after) const;
    void apply_state_changes();
    void apply_state_changes(Voice& voice);
    void add_state_curve(const wwiser::Object& object, const StateGroupUse& group, ParamTest param, double start,
                         double& value, Curve& curve, bool relative = false);
    std::vector<StateStep> state_steps(const wwiser::Object& object, const StateGroupUse& group, ParamTest param,
                                       double from);
    double state_value(const StateGroupUse& group, ParamTest param, std::optional<std::int64_t> state) const;
    std::optional<double> action_play(const wwiser::Object& action, int depth, double at);
    void fade_in(std::size_t from, double seconds, CurveShape shape = CurveShape::Linear);
    std::optional<double> own_source(const wwiser::Object& object, double at);
    void apply_props(const wwiser::Object& sound, Voice& voice);
    std::vector<const wwiser::Object*> output_buses(const wwiser::Object& sound) const;
    void apply_rtpcs(std::span<const Rtpc> rtpcs, Voice& voice, std::uint32_t bank_version, bool bus = false);
    void apply_bus_eq(const wwiser::Object& bus, Voice& voice);
    void apply_states(const NodeView& chunk, Voice& voice, bool bus = false);
    std::size_t mine(int depth) const { return step_at_.at(depth); }
    void push(const wwiser::Object& container, PickStep::Way way, std::size_t count, int depth);
    void pop(int depth) { pick_.steps.resize(mine(depth)); }

    std::optional<double> try_from(const wwiser::Object& container, const std::vector<std::int64_t>& children,
                                   std::size_t index, int depth, double at);
    std::optional<double> random_or_sequence(const wwiser::Object& container, int depth, double at);
    std::size_t choose(const wwiser::Object& container, const NodeView& initial, const std::vector<Item>& items,
                       bool sequence, bool shuffle);
    std::optional<double> play_continuous(const wwiser::Object& container, const NodeView& initial,
                                          const std::vector<Item>& items, const std::vector<std::int64_t>& ids,
                                          bool sequence, bool shuffle, int depth, double at);
    std::size_t random_index(std::int64_t container, const std::vector<Item>& items, bool shuffle, std::size_t avoid);
    std::optional<double> switch_container(const wwiser::Object& container, int depth, double at);
    std::optional<double> play_switch_children(const wwiser::Object& container, const std::vector<std::int64_t>& nodes,
                                               int depth, double at, std::vector<SwitchChildPlay>& playing);
    void switch_changes(const wwiser::Object& container, const std::vector<SwitchGroup>& groups,
                        std::int64_t default_value, int depth, double at, std::vector<SwitchChildPlay>& playing);
    bool sounds_after(const SwitchChildPlay& play, double time) const;
    std::optional<double> together(const wwiser::Object& parent, PickStep::Way way, int depth, double at);
    void crossfade(const std::vector<BlendTrack>& tracks, std::int64_t child, std::size_t from);
    std::optional<double> music_playlist(const wwiser::Object& container, const PlaylistItem& root, int depth,
                                         double at);
    void play_playlist_item(const wwiser::Object& container, const PlaylistItem& item, int depth, PlaylistRun& run);
    void play_playlist_once(const wwiser::Object& container, const PlaylistItem& item, int depth, PlaylistRun& run);
    void play_endless(const wwiser::Object& container, const PlaylistItem& item, int depth, PlaylistRun& run);
    void play_playlist_segment(const wwiser::Object& container, const PlaylistItem& item, int depth, PlaylistRun& run);
    int loop_count(const PlaylistItem& item);
    int loop_count(std::int64_t base, std::int64_t min, std::int64_t max);
    std::vector<const PlaylistItem*> playlist_children(const PlaylistItem& group, const PlaylistItem* first);
    double last_change() const;

    std::optional<double> music_segment(const wwiser::Object& segment, int depth, double at);
    double entry_offset(const wwiser::Object& segment, const MusicSegmentInfo& info, const SegmentEntry& entry);
    void enter_segment(const SegmentPlay& play, const SegmentEntry& entry);
    MusicMeter music_meter(const wwiser::Object& object) const;
    void collect_triggers(const wwiser::Object& segment);
    std::optional<double> music_switch(const wwiser::Object& container, int depth, double at);
    void use_tree_groups(const DecisionTree& tree, const wwiser::Object& container);
    std::vector<std::int64_t> tree_keys(const DecisionTree& tree, double time) const;
    const wwiser::Object* tree_object(const wwiser::Object& container, const DecisionTree& tree,
                                      const std::vector<std::int64_t>& keys);
    TransitionRule rule_for(const wwiser::Object& container, const wwiser::Object* from,
                            const wwiser::Object* to) const;
    std::vector<std::int64_t> ids_up_to(const wwiser::Object* object, const wwiser::Object& container) const;
    std::optional<std::size_t> segment_at(std::size_t first_segment, double time) const;
    std::optional<std::pair<std::size_t, double>> sync_point(std::size_t first_segment, double time,
                                                             std::int64_t sync_type, std::int64_t cue_filter) const;
    void leave(const MusicExit& exit);
    void leave_switch_source(std::size_t first_segment, std::size_t playing, const MusicExit& exit);
    std::optional<double> enter(const wwiser::Object& container, const TransitionRule& rule, double time,
                                double same_time, const wwiser::Object* destination, int depth,
                                std::int64_t source_cue = 0);
    void post_trigger(std::int64_t trigger, double at, int depth);
    std::optional<MusicStinger> stinger_for(const wwiser::Object& segment, std::int64_t trigger) const;
    void drop_silent_voices();
    std::optional<double> music_track(const wwiser::Object& track, int depth, double at);
    std::optional<std::size_t> choose_sub_track(const wwiser::Object& track, const NodeView& initial,
                                                const MusicTrackInfo& info, int depth);
    std::optional<std::size_t> switch_sub_track(const wwiser::Object& track, const NodeView& initial,
                                                const MusicTrackInfo& info, int depth);
    std::optional<double> switch_track(const wwiser::Object& track, const MusicTrackInfo& info, double at);
    std::optional<double> music_clip(const wwiser::Object& track, const MusicTrackInfo& info, std::size_t index,
                                     double at);
    void close_loop();

    const wwiser::Hierarchy& hierarchy_;
    GameValues game_;
    const MediaLength& media_length_;
    PickMemory& memory_;
    std::span<const GameChange> history_;
    Pick pick_;
    std::vector<SegmentPlay> segments_;  // in the order laid
    std::unordered_map<const wwiser::Object*, double> last_music_exit_ms_;
    struct PlaylistPosition {
        std::int64_t last = 0;
        std::int64_t next = 0;
    };
    std::unordered_map<const wwiser::Object*, PlaylistPosition> last_playlist_positions_;
    std::optional<SegmentEntry> entry_;  // for the next segment laid
    bool laying_stinger_ = false;
    std::vector<PickStep> unplayable_steps_;
    std::unordered_map<int, std::size_t> step_at_;
    std::optional<LoopRegion> continuous_loop_;
    std::vector<PausedVoice> paused_;
    std::unordered_map<std::int64_t, std::vector<GroupChange>> event_state_changes_;
    std::unordered_map<std::int64_t, std::optional<std::int64_t>> initial_event_states_;
};

}  // namespace wq::pick_detail
