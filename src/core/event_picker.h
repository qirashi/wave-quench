#pragma once

// The walk behind pick_sound (event_pick.h): what an event or a container
// plays, picked as the game would. Internal to event_pick*.cpp.

#include "core/event_pick.h"

#include "core/bank_view.h"
#include "core/blend.h"
#include "core/music.h"
#include "core/rtpc.h"

#include <wwiser/hierarchy.h>

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace wq::pick_detail {

constexpr int kMaxDepth = 40;       // a broken bank may loop
constexpr double kMaxSeconds = 60;  // continuous containers stop here
constexpr std::size_t kMaxVoices = 64;
constexpr int kInfiniteRounds = 2;       // rounds of an endless continuous container: the 2nd repeats
constexpr double kMaxLoopEnd = 170;      // seconds; the mix stops at 180
constexpr double kMaxPlaylistSeconds = kMaxLoopEnd;  // a music playlist adds no segments after it
constexpr double kTimeTolerance = 1e-3;  // of a play: the .wem and the bank differ in the last ms
constexpr double kUnknownLength = 1.0;   // seconds, a .wem without a length in its header
constexpr double kSilenceDb = -200;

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

// Segments of a music playlist being laid out.
struct PlaylistRun {
    double start = 0;             // of the playlist
    std::optional<double> entry;  // where the entry cue of the next segment goes
    std::optional<double> end;    // of the last voice
    std::size_t played = 0;
};

std::vector<std::int64_t> child_ids(const wwiser::Hierarchy& hierarchy, const wwiser::Object& parent);

class Picker {
public:
    Picker(const wwiser::Hierarchy& hierarchy, const GameValues& game, const MediaLength& media_length,
           PickMemory& memory)
        : hierarchy_(hierarchy), game_(game), media_length_(media_length), memory_(memory) {}

    Pick run(const wwiser::Object& start);

private:
    std::optional<double> walk(const wwiser::Object& object, int depth, double at);
    static std::optional<double> later(std::optional<double> a, std::optional<double> b);
    double uniform(double min, double max);
    std::optional<double> run_action(const wwiser::Object& action, int depth, double at);
    bool set_value(const wwiser::Object& action);
    double default_parameter(std::int64_t id) const;
    double parameter(std::int64_t id) const;
    double use_parameter(std::int64_t id, const Curve& curve);
    std::optional<std::int64_t> group_value(bool state, std::int64_t id) const;
    std::optional<std::int64_t> use_group(bool state, std::int64_t id, const std::vector<GroupUse::Value>& values);
    std::optional<double> action_play(const wwiser::Object& action, int depth, double at);
    void fade_in(std::size_t from, double seconds, CurveShape shape = CurveShape::Linear);
    std::optional<double> own_source(const wwiser::Object& object, double at);
    void apply_props(const wwiser::Object& sound, Voice& voice);
    void apply_rtpcs(const NodeView& initial_rtpc, Voice& voice);
    void apply_states(const NodeView& chunk, Voice& voice);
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
    std::optional<double> together(const wwiser::Object& parent, PickStep::Way way, int depth, double at);
    void crossfade(const std::vector<BlendTrack>& tracks, std::int64_t child, std::size_t from);
    std::optional<double> music_playlist(const wwiser::Object& container, const PlaylistItem& root, int depth,
                                         double at);
    void play_playlist_item(const wwiser::Object& container, const PlaylistItem& item, int depth, PlaylistRun& run);
    std::vector<const PlaylistItem*> playlist_children(const PlaylistItem& group);
    std::optional<double> music_track(const wwiser::Object& track, int depth, double at);
    std::optional<std::size_t> choose_sub_track(const wwiser::Object& track, const NodeView& initial,
                                                const MusicTrackInfo& info, int depth);
    std::optional<std::size_t> switch_sub_track(const wwiser::Object& track, const NodeView& initial,
                                                const MusicTrackInfo& info, int depth);
    std::optional<double> music_clip(const wwiser::Object& track, const MusicTrackInfo& info, std::size_t index,
                                     double at);
    void close_loop();

    const wwiser::Hierarchy& hierarchy_;
    GameValues game_;
    const MediaLength& media_length_;
    PickMemory& memory_;
    Pick pick_;
    std::vector<PickStep> unplayable_steps_;
    std::unordered_map<int, std::size_t> step_at_;
    std::optional<LoopRegion> continuous_loop_;
};

}  // namespace wq::pick_detail
