#pragma once

#include "core/playback_filters.h"
#include "core/rtpc.h"
#include "core/states.h"

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <random>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// What an event (or an action, a container) plays, worked out roughly as the
// game would: the sounds ("voices") with their start, volume, pitch, loops
// and fades. Play actions with their delay, fade-in and probability; Random
// by the weights of its playlist, not repeating the last ones; Sequence the
// next one in order; continuous Random/Sequence one after another with their
// transition (crossfade, delay, trigger rate); Switch all children of the
// chosen value or the default one; Blend all children together. Volume and
// pitch add up from the sound through its parents, with the Randomizer, the
// states (StateChunk) and the curves of game parameters, and the Blend
// crossfades. Gain also includes the output bus and its parents, with their
// game-parameter curves and states. The output path also supplies its filters
// and Parametric EQ. A switch group
// on a game parameter takes its value from the parameter. SetSwitch,
// SetState and SetGameParameter of the event apply before what plays after
// them. Music: the tracks of a segment together, each clip at its place
// (fPlayAt) with its trims, fades and volume and filter curves; a random, sequence or
// switch track plays one sub-track. A playlist plays its groups and segments
// with their loops and the transition rules between the segments; a music
// switch the object of its decision tree. A trigger plays the stinger of the
// music on its sync point. An endless loop (a sound, a continuous container
// or a playlist) is heard once and then repeats its last round until stopped
// (Pick::loop).
//
// Changes of the game values while it plays (GameChange): a music switch goes
// over to the new object by its rule (at the sync point, with the fades and
// the transition segment; the same object starts again unless it continues
// playback); a switch track changes sub-track at its sync point with its
// fades; a Switch container with continuous validation stops or plays its
// children to the end with their fades, as their settings say; a state
// changes the volume and the pitch over its transition time, on music at the
// sync point of the group. Left out: auxiliary sends, other actions, other effects,
// positioning.

namespace wq {

// What the picks remember between plays: positions of sequences and the last
// variants of random containers, by container id.
struct PickMemory {
    std::mt19937 random{std::random_device{}()};
    std::unordered_map<std::int64_t, std::size_t> next;
    std::unordered_map<std::int64_t, std::deque<std::int64_t>> recent;
    std::unordered_map<std::int64_t, std::unordered_set<std::int64_t>> played;  // shuffle: this round
};

// The game the pick plays in: switch and state values by group (a group
// left out plays the default value of each container, a state group "None"),
// and the values of game parameters.
struct GameValues {
    std::unordered_map<std::int64_t, std::int64_t> switches;  // switch group -> switch
    std::unordered_map<std::int64_t, std::int64_t> states;    // state group -> state
    std::unordered_map<std::int64_t, double> parameters;      // game parameter -> value
    // Init.bnk: the value a parameter has before the game sets it, the
    // switch groups a game parameter drives (a switch the game sets wins) and
    // how long a state group takes to change.
    std::unordered_map<std::int64_t, double> parameter_defaults;
    std::unordered_map<std::int64_t, SwitchOnParameter> parameter_switches;
    std::unordered_map<std::int64_t, StateTransitions> state_transitions;
    std::optional<bool> maximum_filter_accumulation;  // STMG uFilterBehavior
};

// The Init.bnk part of GameValues from the global settings of the banks.
void read_game_settings(std::span<const wwiser::Root* const> banks, GameValues& game);

// A switch or state group the pick depends on.
struct GroupUse {
    bool state = false;
    std::int64_t id = 0;
    std::optional<std::int64_t> value;  // played with; none: the defaults of the containers
    bool set_by_event = false;
    // Values the banks know: of the Switch containers (with what they play,
    // for a name when the value has none) and of the states that change properties.
    struct Value {
        std::int64_t id = 0;
        const wwiser::Object* plays = nullptr;
    };
    std::vector<Value> values;
};

// A game parameter the pick depends on: its curves, from the first point to the last.
struct ParameterUse {
    std::int64_t id = 0;
    double min = 0;
    double max = 0;
    double value = 0;  // played with
    bool set_by_event = false;
};

// A container on the way to the sounds and what it chose.
struct PickStep {
    enum class Way : std::uint8_t {
        Random,
        Shuffle,
        Sequence,
        Continuous,
        Switch,
        Blend,
        Together,
        Playlist,
        MusicSwitch,
    };

    const wwiser::Object* container = nullptr;
    Way way = Way::Random;
    std::size_t index = 0;  // of the chosen child (Switch: of the value; Continuous, Playlist: played)
    std::size_t count = 0;  // children to choose from (Switch: values)
    std::int64_t value = 0;                    // Switch: the value it plays
    std::vector<const wwiser::Field*> values;  // Switch: its values (ulSwitchID), for their names
    std::int64_t group = 0;                    // Switch: its switch or state group
    bool state = false;
    const wwiser::Object* plays = nullptr;  // MusicSwitch: the object of the tree, nullptr: nothing
};

// Seconds of the mix that repeat until the sound is stopped; of a .wem, the
// part its later plays repeat.
struct LoopRegion {
    double start = 0;
    double end = 0;
};

// One sound of the plan. Times in seconds from the start of the event.
struct Voice {
    const wwiser::Object* sound = nullptr;
    wwiser::MediaRef media;
    double start = 0;
    double length = 0;  // of one play of the source at its pitch
    double offset = 0;  // into the first play: a music clip trimmed at its start
    double volume_db = 0;
    double pitch_cents = 0;
    int plays = 1;           // the source repeats (Loop of the sound)
    bool infinite = false;   // loops forever: `plays` reach the end of Pick::loop
    double fade_in = 0;
    double fade_out = 0;     // before `end`
    CurveShape fade_in_shape = CurveShape::Linear;
    CurveShape fade_out_shape = CurveShape::Linear;
    std::optional<double> end;  // cut here (a crossfade to the next one)
    Curve volume;               // dB by seconds of the mix (a music clip's automation); none: 0 dB
    Curve pitch;                // cents by seconds of the mix, added (a state changing); none: 0
    PlaybackFilters filters;
    // A sound repeats the loop of its .wem ("smpl") if it has one: the first
    // play goes up to its end, the later ones repeat it, the rest of the .wem
    // follows the last. A music clip repeats all of the .wem.
    bool wem_loop = false;
    // That loop, in seconds of one play at its pitch; none: each play is all
    // of the .wem. With it `offset` goes on through the rounds.
    std::optional<LoopRegion> source_loop;

    // One round of what repeats, and where the first one ends.
    double period() const { return source_loop ? source_loop->end - source_loop->start : length; }
    double first_round_end() const { return source_loop ? source_loop->end : length; }
    // Seconds of `count` plays (at least one).
    double heard(int count) const { return length + (std::max(count, 1) - 1) * period(); }
    double stop() const { return end.value_or(start + heard(plays) - offset); }
};

// A change of music the pick made: a music switch went from one object to
// another (either may be nothing), or a trigger played a stinger.
struct MusicTransition {
    double at = 0;  // seconds: the sync point
    const wwiser::Object* container = nullptr;
    const wwiser::Object* from = nullptr;
    const wwiser::Object* to = nullptr;
    std::int64_t trigger = 0;  // a stinger: its trigger, `to` its segment
};

struct Pick {
    std::vector<PickStep> steps;
    std::vector<Voice> voices;
    std::vector<GroupUse> groups;
    std::vector<ParameterUse> parameters;
    GameValues set;  // what the event set (its states stay set in the game)
    std::optional<LoopRegion> loop;  // something loops forever
    int skipped_actions = 0;  // not imitated: Stop, Pause, Seek...
    std::vector<MusicTransition> transitions;
    std::vector<std::int64_t> triggers;  // of the stingers of the music played
};

// What the game does while the pick plays, from `at` seconds of the mix
// on: the switch and state values it has then, or a trigger it posts. The
// music switches go over to the new values by their transitions; the rest of
// the pick plays with the values of the GameValues given to pick_sound.
struct GameChange {
    double at = 0;
    GameValues values;
    std::int64_t trigger = 0;  // 0: a change of values
};

// The length of a .wem (0 if unknown), its loop ("smpl"), and cue markers in seconds.
struct MediaTime {
    double seconds = 0;
    std::optional<LoopRegion> loop;
    std::vector<double> markers;
};

// The time of a .wem, if it's in the open files.
using MediaLength = std::function<std::optional<MediaTime>(std::int64_t media_id)>;

// `history`: the values the music starts with (at 0) and what changed since,
// in time order; empty: the music plays with `game` all along.
Pick pick_sound(const wwiser::Hierarchy& hierarchy, const wwiser::Object& start, const GameValues& game,
                const MediaLength& media_length, PickMemory& memory, std::span<const GameChange> history = {});

}  // namespace wq
