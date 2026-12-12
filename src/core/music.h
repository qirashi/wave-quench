#pragma once

#include "core/bank_view.h"
#include "core/rtpc.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Interactive music of a bank: tracks with their clips and clip automation,
// segments with cues, the playlists of playlist containers and the
// transition rules of music containers. Read once from the parsed bank for
// the project export, and later for playback of music events.

namespace wq {

// AkClipAutomationType (v112+).
enum class ClipAutomationType : std::uint8_t {
    Volume = 0,
    Lowpass = 1,
    Highpass = 2,
    FadeIn = 3,
    FadeOut = 4,
};

// A curve on one clip of a track. X: seconds from the start of the clip;
// Y: dB for volume (stored as a dB curve), 0..100 for filters, gain 0..1 for fades.
struct ClipAutomation {
    std::size_t clip = 0;  // index in MusicTrackInfo::clips
    ClipAutomationType type = ClipAutomationType::Volume;
    Curve curve;
};

// One clip of a track (AkTrackSrcInfo), times in ms.
struct MusicClip {
    std::size_t sub_track = 0;
    std::int64_t source_id = 0;
    std::int64_t event_id = 0;  // MIDI/event clips; 0 for audio
    double play_at = 0;         // where the source starts in the segment
    double begin_trim = 0;      // from the start of the source
    double end_trim = 0;        // from the end of the source: <= 0 trims, > 0 repeats the source
    double source_duration = 0;
};

// AkMusicTrackType (v90+).
enum class MusicTrackType : std::uint8_t {
    Normal = 0,
    RandomStep = 1,
    SequenceStep = 2,
    Switch = 3,
};

// One fade of a transition (AkMusicFade).
struct MusicFade {
    std::int64_t time_ms = 0;
    CurveShape shape = CurveShape::Linear;
    std::int64_t offset_ms = 0;
};

// What a switch track plays by the value of a game sync group, and how it
// changes sub-track (TrackSwitchInfo).
struct TrackSwitch {
    bool state = false;  // AkGroupType: 0 switch, 1 state
    std::int64_t group_id = 0;
    std::int64_t default_value = 0;
    std::vector<std::int64_t> values;  // the value of each sub-track, in order
    MusicFade source_fade;
    std::int64_t sync_type = 0;  // AkSyncType
    std::int64_t cue_filter = 0;  // FNV of a custom cue name
    MusicFade destination_fade;
};

struct MusicTrackInfo {
    MusicTrackType type = MusicTrackType::Normal;
    std::size_t sub_tracks = 0;  // also the empty ones of random and sequence tracks
    std::vector<MusicClip> clips;
    std::vector<ClipAutomation> automation;
    std::int64_t look_ahead_ms = 100;
    std::optional<TrackSwitch> switching;  // switch tracks only
};

// A marker of a segment: entry, exit (ids are FNV hashes of "Entry Cue" and
// "Exit Cue") or a custom cue with its name.
struct MusicCue {
    std::int64_t id = 0;
    double position_ms = 0;
    std::string name;
};

struct MusicSegmentInfo {
    double duration_ms = 0;
    std::vector<MusicCue> cues;
};

std::uint32_t entry_cue_id();
std::uint32_t exit_cue_id();

// Where the entry and exit cues of a segment are: its start and its end if it has none.
double entry_cue_ms(const MusicSegmentInfo& segment);
double exit_cue_ms(const MusicSegmentInfo& segment);

// A FadeIn or FadeOut automation of a clip as a fade: a fade in goes from
// the clip start to its last point; a fade out from the point before the
// last one to the end of the clip (its length is exact, the points are floats).
struct ClipFade {
    double seconds = 0;
    CurveShape shape = CurveShape::Linear;
};
std::optional<ClipFade> clip_fade(const ClipAutomation& automation, double clip_seconds);

// Tempo and grid of a music object (AkMeterInfo).
struct MusicMeter {
    double grid_period_ms = 0;
    double grid_offset_ms = 0;
    double tempo = 120;
    std::int64_t beats_per_bar = 4;
    std::int64_t beat_value = 4;
    bool own = false;  // set on this object, not inherited
    std::uint32_t bank_version = 0;
};

// RSType of a playlist group; segments have None.
enum class PlaylistMode : std::int8_t {
    None = -1,
    ContinuousSequence = 0,
    StepSequence = 1,
    ContinuousRandom = 2,
    StepRandom = 3,
};

// A group or a segment of a playlist (AkMusicRanSeqPlaylistItem).
struct PlaylistItem {
    std::int64_t id = 0;          // playlistItemID
    std::int64_t segment_id = 0;  // 0 for a group
    PlaylistMode mode = PlaylistMode::None;
    std::int64_t loop = 1;  // 0: infinite
    std::int64_t loop_min = 0;  // random offset of the loop count
    std::int64_t loop_max = 0;
    double weight = 50;  // 0.001..100 (the bank keeps it * 1000)
    std::int64_t avoid_repeat = 0;
    bool using_weight = false;
    bool shuffle = false;
    std::vector<PlaylistItem> children;
};

// The segment played between the source and the destination.
struct TransitionSegment {
    std::int64_t segment_id = 0;
    MusicFade fade_in;
    MusicFade fade_out;
    bool play_pre_entry = false;
    bool play_post_exit = false;
};

// A transition rule of a music container (AkMusicTransitionRule); -1 in the
// sources or destinations means any object.
struct TransitionRule {
    std::vector<std::int64_t> sources;
    std::vector<std::int64_t> destinations;

    MusicFade source_fade;
    std::int64_t sync_type = 0;  // AkSyncType: 0 immediate ... 7 exit cue
    std::int64_t source_cue_filter = 0;  // FNV of a custom cue name
    bool play_post_exit = false;

    MusicFade destination_fade;
    std::int64_t destination_cue_filter = 0;
    std::int64_t jump_to_id = 0;  // playlist item
    std::int64_t jump_to_type = 0;  // AkJumpToSelType
    std::int64_t entry_type = 0;    // AkEntryType
    bool play_pre_entry = false;
    bool match_source_cue_name = false;

    std::optional<TransitionSegment> transition;
};

// A stinger of a music object (CAkStinger): the segment a trigger plays over the music.
struct MusicStinger {
    std::int64_t trigger_id = 0;
    std::int64_t segment_id = 0;  // 0: none
    std::int64_t sync_type = 0;   // AkSyncType
    std::int64_t cue_filter = 0;  // FNV of a custom cue name
    std::int64_t dont_repeat_ms = 0;
    std::int64_t segment_look_ahead = 0;  // 0 or 1
};

// "MusicNodeParams" of a segment or a container: also below
// "MusicTransNodeParams" of containers. Empty for tracks.
NodeView music_node_params(const NodeView& initial);

// "NodeBaseParams" of an audio or music object (music keeps it in "MusicNodeParams").
NodeView node_base(const wwiser::Object& object);

MusicMeter read_music_meter(const NodeView& music_node_params);
std::vector<MusicStinger> read_music_stingers(const NodeView& music_node_params);

// Initial values of a CAkMusicTrack / CAkMusicSegment.
MusicTrackInfo read_music_track(const NodeView& initial);
MusicSegmentInfo read_music_segment(const NodeView& initial);

// The root group of the playlist of a CAkMusicRanSeqCntr; nullopt if it has none.
std::optional<PlaylistItem> read_music_playlist(const NodeView& initial);

// Transition rules of a playlist or switch container, in bank order.
std::vector<TransitionRule> read_transition_rules(const NodeView& initial);

}  // namespace wq
