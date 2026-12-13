// The Picker in music switches, transitions and stingers: where the music
// leaves what plays (the sync point of the rule) and how the destination
// comes in (its cue, fades, the transition segment between them).

#include "core/event_picker.h"

#include "core/bank_view.h"
#include "core/decision_tree.h"
#include "core/music.h"
#include "core/music_sync.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <cmath>

namespace wq::pick_detail {

namespace {

constexpr double kSyncTolerance = 1e-3;  // seconds: a sync point on the exit cue

enum class PlaylistJump : std::int64_t { Start, SpecificItem, LastPlayedSegment, NextSegment };

double seconds(std::int64_t ms) {
    return static_cast<double>(ms) / 1000.0;
}

std::int64_t custom_cue_at(const SegmentPlay& play, double time) {
    const auto cue = std::ranges::find_if(play.info.cues, [&](const MusicCue& marker) {
        return is_custom_cue(marker) && std::abs(time - play.start - marker.position_ms / 1000.0) < kTimeTolerance;
    });
    return cue != play.info.cues.end() ? cue->id : 0;
}

}  // namespace

// A music switch: the object its decision tree gives for the values the
// music starts with, and at each change of the values while it plays the
// one for the new values, by the transition rule from the one playing. The
// same object goes on, or starts again if the switch doesn't continue
// playback (bIsContinuePlayback).
std::optional<double> Picker::music_switch(const wwiser::Object& container, int depth, double at) {
    const NodeView initial = initial_values(container);
    const DecisionTree tree = read_decision_tree(initial);
    const bool continues = initial.integer_or("bIsContinuePlayback", 1) != 0;
    use_tree_groups(tree, container);
    push(container, PickStep::Way::MusicSwitch, decision_paths(tree).size(), depth);
    const std::size_t step = mine(depth);
    const std::size_t first_voice = pick_.voices.size();
    auto keys = tree_keys(tree, at);
    const wwiser::Object* playing = tree_object(container, tree, keys);
    pick_.steps[step].plays = playing;
    std::size_t first_segment = segments_.size();
    if (playing) {
        walk(*playing, depth + 1, at);
    }
    for (const GameChange& change : history_) {
        if (change.trigger != 0 || change.at <= at) {
            continue;
        }
        auto next_keys = tree_keys(tree, change.at);
        if (next_keys == keys) {
            continue;  // the change is of other groups
        }
        keys = std::move(next_keys);
        const wwiser::Object* next = tree_object(container, tree, keys);
        if (next == playing && (continues || !next)) {
            continue;
        }
        const auto source = segment_at(first_segment, change.at);
        const TransitionRule rule = rule_for(container, source ? segments_[*source].segment : playing, next);
        if (static_cast<MusicSync>(rule.sync_type) == MusicSync::ExitNever) {
            continue;
        }
        // The fades may start before the sync point, not before the change.
        const double out_lead = rule.source_fade.time_ms > 0 ? seconds(rule.source_fade.offset_ms) : 0.0;
        const double in_lead = rule.destination_fade.time_ms > 0 ? -seconds(rule.destination_fade.offset_ms) : 0.0;
        const double lead = std::max({out_lead, in_lead, 0.0});
        const double from = change.at + lead;
        const auto point = sync_point(first_segment, from, rule.sync_type, rule.source_cue_filter);
        const double time = point ? point->second : from;
        double same_time = 0;
        std::int64_t source_cue = 0;
        if (point) {
            const SegmentPlay& play = segments_[point->first];
            same_time = time - play.entry();
            source_cue = custom_cue_at(play, time);
            const double position_ms = (time - play.start) * 1000.0;
            last_music_exit_ms_[play.segment] = position_ms < exit_cue_ms(play.info) - kSyncTolerance * 1000.0
                                                    ? std::max(position_ms, entry_cue_ms(play.info))
                                                    : entry_cue_ms(play.info);
            if (play.playlist) {
                const auto queued = std::span(segments_).subspan(point->first + 1);
                const auto next_item = std::ranges::find(queued, play.playlist, &SegmentPlay::playlist);
                last_playlist_positions_[play.playlist] =
                    PlaylistPosition{play.playlist_item, next_item == queued.end() ? 0 : next_item->playlist_item};
            }
            const bool on_exit = std::abs(time - play.exit()) < kSyncTolerance;
            leave_switch_source(first_segment, point->first,
                                {time, 0, 0, rule.play_post_exit && on_exit, rule.source_fade});
        }
        continuous_loop_.reset();  // a new loop comes with the destination
        pick_.transitions.push_back({time, &container, playing, next, 0});
        first_segment = segments_.size();
        enter(container, rule, time, same_time, next, depth, source_cue);
        playing = next;
        pick_.steps[step].plays = next;
    }
    std::optional<double> end;
    for (std::size_t i = first_voice; i < pick_.voices.size(); ++i) {
        if (!silent(pick_.voices[i])) {
            end = later(end, pick_.voices[i].stop());
        }
    }
    if (!end) {
        pop(depth);
    }
    return end;
}

// The groups of the tree go to the list with the values its paths name.
void Picker::use_tree_groups(const DecisionTree& tree, const wwiser::Object& container) {
    const auto paths = decision_paths(tree);
    for (std::size_t level = 0; level < tree.arguments.size(); ++level) {
        std::vector<GroupUse::Value> values;
        for (const DecisionPath& path : paths) {
            const std::int64_t key = path.keys[level];
            if (key != 0 && std::ranges::find(values, key, &GroupUse::Value::id) == values.end()) {
                const auto* plays = tree.arguments.size() == 1 && path.audio_node_id != 0
                                        ? hierarchy_.object(path.audio_node_id, container)
                                        : nullptr;
                values.push_back({key, plays});
            }
        }
        use_group(tree.arguments[level].state, tree.arguments[level].group_id, values);
    }
}

// The values of the groups of the tree at `time`; a group without one is 0, "any".
std::vector<std::int64_t> Picker::tree_keys(const DecisionTree& tree, double time) const {
    std::vector<std::int64_t> keys;
    for (const DecisionArgument& argument : tree.arguments) {
        keys.push_back(group_value_at(argument.state, argument.group_id, time).value_or(0));
    }
    return keys;
}

const wwiser::Object* Picker::tree_object(const wwiser::Object& container, const DecisionTree& tree,
                                          const std::vector<std::int64_t>& keys) {
    const std::int64_t id = decision_leaf(tree, keys, memory_.random);
    return id != 0 ? hierarchy_.object(id, container) : nullptr;
}

// The rule of the container from one object to another (either may be
// nothing); Wwise's default without one.
TransitionRule Picker::rule_for(const wwiser::Object& container, const wwiser::Object* from,
                                const wwiser::Object* to) const {
    const auto rules = read_transition_rules(initial_values(container));
    const auto from_ids = ids_up_to(from, container);
    const auto to_ids = ids_up_to(to, container);
    if (const TransitionRule* rule = find_transition_rule(rules, from_ids, to_ids)) {
        return *rule;
    }
    return default_transition_rule();
}

// The ids an object goes by in the rules of the container: its own and
// those of the objects between them; 0 for nothing.
std::vector<std::int64_t> Picker::ids_up_to(const wwiser::Object* object, const wwiser::Object& container) const {
    std::vector<std::int64_t> ids;
    int levels = 0;
    for (const wwiser::Object* node = object; node && node != &container && levels < kMaxDepth;
         node = hierarchy_.parent(*node), ++levels) {
        if (const auto id = wwiser::Hierarchy::id(*node)) {
            ids.push_back(*id);
        }
    }
    if (ids.empty()) {
        ids.push_back(0);
    }
    return ids;
}

// The segment playing at `time` among those laid from `first_segment`: the
// last one whose entry cue has come, while its exit hasn't passed.
std::optional<std::size_t> Picker::segment_at(std::size_t first_segment, double time) const {
    std::optional<std::size_t> found;
    for (std::size_t i = first_segment; i < segments_.size(); ++i) {
        if (segments_[i].stinger) {
            continue;
        }
        if (!found || segments_[i].entry() <= time) {
            found = i;
        }
    }
    if (found && segments_[*found].exit() + kSyncTolerance < time) {
        return std::nullopt;  // the music laid has ended
    }
    return found;
}

// The first sync point at `time` or later in the segments laid from
// `first_segment`, and the segment it is in. Past the last one: its exit.
std::optional<std::pair<std::size_t, double>> Picker::sync_point(std::size_t first_segment, double time,
                                                                 std::int64_t sync_type,
                                                                 std::int64_t cue_filter) const {
    if (static_cast<MusicSync>(sync_type) == MusicSync::ExitNever) {
        return std::nullopt;
    }
    std::optional<std::size_t> last;
    for (std::size_t i = first_segment; i < segments_.size(); ++i) {
        const SegmentPlay& play = segments_[i];
        if (play.stinger) {
            continue;
        }
        last = i;
        if (play.exit() + kSyncTolerance < time) {
            continue;
        }
        if (const auto ms = next_sync_ms(play.info, play.meter, sync_type, cue_filter, (time - play.start) * 1000.0)) {
            return std::pair{i, std::max(play.start + *ms / 1000.0, time)};
        }
    }
    if (last) {
        return std::pair{*last, std::max(segments_[*last].exit(), time)};
    }
    return std::nullopt;
}

// The voices stop at the exit: with the post-exit they play on (the
// segment ends there), with a fade-out they fade from its offset before.
void Picker::leave(const MusicExit& exit) {
    const double fade = seconds(exit.fade_out.time_ms);
    const double begin = exit.time - seconds(exit.fade_out.offset_ms);
    for (std::size_t i = exit.first_voice; i < exit.end_voice && i < pick_.voices.size(); ++i) {
        Voice& voice = pick_.voices[i];
        if (!exit.post_exit) {
            end_voice_at(voice, exit.time);
        }
        if (fade > 0) {
            fade_voice_out(voice, begin, fade, exit.fade_out.shape);
        }
    }
}

// What a switch played stops at the exit: the segment playing then and the
// ones before it still sounding as the rule says, the segments laid after
// it from then on (their pre-entry may have started), and these leave the
// list of what plays.
void Picker::leave_switch_source(std::size_t first_segment, std::size_t playing, const MusicExit& exit) {
    for (std::size_t i = first_segment; i < segments_.size(); ++i) {
        const SegmentPlay& play = segments_[i];
        if (play.stinger) {
            continue;
        }
        MusicExit own = exit;
        own.first_voice = play.first_voice;
        own.end_voice = play.end_voice;
        own.post_exit = exit.post_exit && i <= playing;
        leave(own);
    }
    std::vector<SegmentPlay> kept(segments_.begin(), segments_.begin() + static_cast<std::ptrdiff_t>(first_segment));
    for (std::size_t i = first_segment; i < segments_.size(); ++i) {
        if (segments_[i].stinger || i <= playing) {
            kept.push_back(std::move(segments_[i]));
        }
    }
    segments_ = std::move(kept);
}

// The destination comes in at `time`: after the transition segment of the
// rule if it has one (its entry cue on `time`, the destination on its exit
// cue), on the cue the rule asks for, with its fade-in.
std::optional<double> Picker::enter(const wwiser::Object& container, const TransitionRule& rule, double time,
                                    double same_time, const wwiser::Object* destination, int depth,
                                    std::int64_t source_cue) {
    std::optional<double> end;
    if (rule.transition && rule.transition->segment_id != 0) {
        const TransitionSegment& bridge = *rule.transition;
        if (const auto* segment = hierarchy_.object(bridge.segment_id, container)) {
            entry_ = SegmentEntry{time, 0, 0, 0, bridge.play_pre_entry, bridge.fade_in};
            const std::size_t index = segments_.size();
            end = walk(*segment, depth + 1, time);
            entry_.reset();
            if (segments_.size() > index) {
                const SegmentPlay play = segments_[index];
                leave({play.exit(), play.first_voice, play.end_voice, bridge.play_post_exit, bridge.fade_out});
                time = play.exit();
                same_time = 0;
            }
        }
    }
    if (destination) {
        std::int64_t playlist_item = 0;
        const auto previous = last_playlist_positions_.find(destination);
        switch (static_cast<PlaylistJump>(rule.jump_to_type)) {
            case PlaylistJump::SpecificItem: playlist_item = rule.jump_to_id; break;
            case PlaylistJump::LastPlayedSegment:
                if (previous != last_playlist_positions_.end()) {
                    playlist_item = previous->second.last;
                }
                break;
            case PlaylistJump::NextSegment:
                if (previous != last_playlist_positions_.end()) {
                    playlist_item = previous->second.next;
                }
                break;
            case PlaylistJump::Start: break;
        }
        const auto cue_filter = rule.match_source_cue_name ? source_cue : rule.destination_cue_filter;
        const auto entry_type = rule.match_source_cue_name && source_cue == 0 &&
                                        rule.entry_type == static_cast<std::int64_t>(MusicEntry::RandomCustomCue)
                                    ? static_cast<std::int64_t>(MusicEntry::EntryCue)
                                    : rule.entry_type;
        entry_ = SegmentEntry{
            time, entry_type, cue_filter, same_time, rule.play_pre_entry, rule.destination_fade, playlist_item};
        end = later(end, walk(*destination, depth + 1, time));
        entry_.reset();
    }
    return end;
}

// A trigger: the stinger of the music playing then plays its segment on
// its sync point, over the music (its pre-entry before, its post-exit after).
void Picker::post_trigger(std::int64_t trigger, double at, int depth) {
    const auto playing = segment_at(0, at);
    if (!playing || trigger == 0) {
        return;
    }
    const wwiser::Object& music = *segments_[*playing].segment;
    const auto stinger = stinger_for(music, trigger);
    const auto* segment = stinger && stinger->segment_id != 0 ? hierarchy_.object(stinger->segment_id, music) : nullptr;
    if (!segment) {
        return;
    }
    const auto previous = std::ranges::find_if(pick_.transitions.rbegin(), pick_.transitions.rend(),
                                               [&](const MusicTransition& item) { return item.trigger == trigger; });
    if (previous != pick_.transitions.rend() && at < previous->at + seconds(stinger->dont_repeat_ms)) {
        return;
    }
    std::optional<double> sync;
    auto remaining = stinger->segment_look_ahead;
    for (std::size_t i = *playing; i < segments_.size(); ++i) {
        const SegmentPlay& play = segments_[i];
        if (play.stinger) {
            continue;
        }
        const auto point = next_sync_ms(play.info, play.meter, stinger->sync_type, stinger->cue_filter,
                                        (std::max(at, play.entry()) - play.start) * 1000.0);
        if (point) {
            sync = std::max(at, play.start + *point / 1000.0);
            break;
        }
        if (remaining-- <= 0) {
            break;
        }
    }
    if (!sync) {
        return;
    }
    entry_ = SegmentEntry{*sync, 0, 0, 0, true, {}};
    laying_stinger_ = true;
    walk(*segment, depth + 1, *sync);
    laying_stinger_ = false;
    entry_.reset();
    pick_.transitions.push_back({*sync, nullptr, nullptr, segment, trigger});
}

// The stinger of the trigger on the segment or the nearest music above it.
std::optional<MusicStinger> Picker::stinger_for(const wwiser::Object& segment, std::int64_t trigger) const {
    int levels = 0;
    for (const wwiser::Object* node = &segment; node && node->name().starts_with("CAkMusic") && levels < kMaxDepth;
         node = hierarchy_.parent(*node), ++levels) {
        for (const MusicStinger& stinger : read_music_stingers(music_node_params(initial_values(*node)))) {
            if (stinger.trigger_id == trigger) {
                return stinger;
            }
        }
    }
    return std::nullopt;
}

}  // namespace wq::pick_detail
