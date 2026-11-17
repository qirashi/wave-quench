#pragma once

#include "core/music.h"
#include "core/value_spec.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// When interactive music changes: the sync points of a segment where a
// transition or a stinger starts (AkSyncType), the cues a destination starts
// at (AkEntryType) and the transition rule between two objects. Times are ms
// from the start of the segment. The grid, bars and beats count from the
// entry cue; a beat is 60000 / tempo ms (AkMeterInfo).

namespace wq {

// AkSyncType.
enum class MusicSync : std::int64_t {
    Immediate = 0,
    NextGrid = 1,
    NextBar = 2,
    NextBeat = 3,
    NextCue = 4,
    NextCustomCue = 5,
    EntryCue = 6,
    ExitCue = 7,
    ExitNever = 8,
    LastExitPosition = 9,
};

// AkEntryType: where in the destination it starts.
enum class MusicEntry : std::int64_t {
    EntryCue = 0,
    SameTime = 1,
    RandomCue = 2,
    RandomCustomCue = 3,
    LastExitTime = 4,
};

// How a sync type (of a transition rule, a stinger) and an entry type are
// chosen, as the authoring tool names them.
const ValueSpec& sync_type_spec();
const ValueSpec& entry_type_spec();

// A cue of the segment other than its entry and exit.
bool is_custom_cue(const MusicCue& cue);

// The first sync point at `from_ms` or later, no later than the exit cue;
// none if the rest of the segment has none (the next segment may have one)
// or the sync never exits. A custom cue matches the filter (an FNV hash of
// its name), any custom cue without one.
std::optional<double> next_sync_ms(const MusicSegmentInfo& segment, const MusicMeter& meter, std::int64_t sync_type,
                                   std::int64_t cue_filter, double from_ms);

// The cues the destination may start at, by AkEntryType: the entry cue,
// itself or among the custom ones (RandomCue), the custom ones of the filter
// (RandomCustomCue; the entry cue if there are none). SameTime and
// LastExitTime start at the entry cue here: the caller moves SameTime on by
// the time the source played after its own entry cue.
std::vector<double> entry_cues_ms(const MusicSegmentInfo& segment, std::int64_t entry_type, std::int64_t cue_filter);

// The rule Wwise uses: the list is read from the bottom, the first one whose
// source and destination match wins. An id of -1 matches anything; `from`
// and `to` are the ids an object goes by (a segment and the containers above
// it). nullptr if none matches.
const TransitionRule* find_transition_rule(std::span<const TransitionRule> rules, std::span<const std::int64_t> from,
                                           std::span<const std::int64_t> to);

// What a music container does without a rule that matches: Wwise's default,
// at the exit cue, with the post-exit and the pre-entry, from the entry cue.
TransitionRule default_transition_rule();

}  // namespace wq
