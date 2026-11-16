// The Picker in music: playlists, tracks with their sub-tracks and clips.

#include "core/event_picker.h"

#include "core/bank_view.h"
#include "core/music.h"
#include "core/states.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <cmath>


namespace wq::pick_detail {

namespace {

std::size_t segment_count(const PlaylistItem& item) {
    std::size_t count = item.segment_id != 0 ? 1 : 0;
    for (const PlaylistItem& child : item.children) {
        count += segment_count(child);
    }
    return count;
}

}  // namespace

// A music playlist without its transitions and loops: each segment once,
// one after another, the entry cue of the next one on the exit cue of the
// last one.
std::optional<double> Picker::music_playlist(const wwiser::Object& container, const PlaylistItem& root, int depth,
                                             double at) {
    push(container, PickStep::Way::Playlist, segment_count(root), depth);
    PlaylistRun run{at};
    play_playlist_item(container, root, depth, run);
    if (!run.end) {
        pop(depth);
        return std::nullopt;
    }
    pick_.steps[mine(depth)].index = run.played;
    return run.end;
}

// The first segment plays from its start, the next ones with what they
// have before the entry cue.
void Picker::play_playlist_item(const wwiser::Object& container, const PlaylistItem& item, int depth,
                                PlaylistRun& run) {
    if (item.segment_id == 0) {
        for (const PlaylistItem* child : playlist_children(item)) {
            play_playlist_item(container, *child, depth, run);
        }
        return;
    }
    const auto* segment = hierarchy_.object(item.segment_id, container);
    if (!segment || run.entry.value_or(run.start) - run.start > kMaxPlaylistSeconds ||
        pick_.voices.size() >= kMaxVoices) {
        return;
    }
    const MusicSegmentInfo info = read_music_segment(initial_values(*segment));
    const double start = run.entry ? std::max(*run.entry - entry_cue_ms(info) / 1000.0, run.start) : run.start;
    if (const auto end = walk(*segment, depth + 1, start)) {
        run.end = later(run.end, end);
        ++run.played;
    }
    run.entry = start + exit_cue_ms(info) / 1000.0;
}

// The items of a group that play: all of a continuous one in their order,
// one of a step one (the next one, or one by weight).
std::vector<const PlaylistItem*> Picker::playlist_children(const PlaylistItem& group) {
    std::vector<const PlaylistItem*> out;
    if (group.children.empty()) {
        return out;
    }
    if (group.mode == PlaylistMode::StepSequence) {
        auto& next = memory_.next[group.id];
        const std::size_t index = next % group.children.size();
        next = index + 1;
        out.push_back(&group.children[index]);
        return out;
    }
    if (group.mode == PlaylistMode::StepRandom) {
        std::vector<Item> items;
        for (const PlaylistItem& child : group.children) {
            items.push_back({child.id, group.using_weight ? child.weight : 1.0});
        }
        const auto avoid = static_cast<std::size_t>(std::max<std::int64_t>(group.avoid_repeat, 0));
        out.push_back(&group.children[random_index(group.id, items, group.shuffle, avoid)]);
        return out;
    }
    for (const PlaylistItem& child : group.children) {
        out.push_back(&child);
    }
    return out;
}

// A music track: the clips of its sub-track at their places in the
// segment. A random or sequence track plays one sub-track, maybe an empty
// one; a switch track the sub-track of the value of its group.
std::optional<double> Picker::music_track(const wwiser::Object& track, int depth, double at) {
    const NodeView initial = initial_values(track);
    const MusicTrackInfo info = read_music_track(initial);
    const auto sub_track = choose_sub_track(track, initial, info, depth);
    if (!sub_track) {
        return std::nullopt;
    }
    std::optional<double> end;
    for (std::size_t i = 0; i < info.clips.size(); ++i) {
        if (info.type == MusicTrackType::Normal || info.clips[i].sub_track == *sub_track) {
            end = later(end, music_clip(track, info, i, at));
        }
    }
    return end;
}

// The sub-track that plays (any of a normal track), nothing if none does.
// Other than a normal track, the track gets a step in the list.
std::optional<std::size_t> Picker::choose_sub_track(const wwiser::Object& track, const NodeView& initial,
const MusicTrackInfo& info, int depth) {
    const auto id = wwiser::Hierarchy::id(track).value_or(0);
    const std::size_t count = std::max<std::size_t>(info.sub_tracks, 1);
    switch (info.type) {
        case MusicTrackType::Normal: return 0;
        case MusicTrackType::RandomStep: {
            std::vector<Item> items;
            for (std::size_t i = 0; i < count; ++i) {
                items.push_back({static_cast<std::int64_t>(i), 1});
            }
            push(track, PickStep::Way::Random, count, depth);
            const std::size_t index = random_index(id, items, false, 0);
            pick_.steps[mine(depth)].index = index;
            return index;
        }
        case MusicTrackType::SequenceStep: {
            auto& next = memory_.next[id];
            push(track, PickStep::Way::Sequence, count, depth);
            const std::size_t index = next % count;
            next = index + 1;
            pick_.steps[mine(depth)].index = index;
            return index;
        }
        case MusicTrackType::Switch: return switch_sub_track(track, initial, info, depth);
    }
    return std::nullopt;
}

// The sub-track of the value of the group (its default value when the group is left out).
std::optional<std::size_t> Picker::switch_sub_track(const wwiser::Object& track, const NodeView& initial,
const MusicTrackInfo& info, int depth) {
    if (!info.switching) {
        return std::nullopt;
    }
    const TrackSwitch& switching = *info.switching;
    std::vector<GroupUse::Value> values;
    for (const auto value : switching.values) {
        values.push_back({value, nullptr});
    }
    const std::int64_t value =
        use_group(switching.state, switching.group_id, values).value_or(switching.default_value);
    push(track, PickStep::Way::Switch, switching.values.size(), depth);
    PickStep& step = pick_.steps.back();
    step.value = value;
    step.group = switching.group_id;
    step.state = switching.state;
    for (const NodeView& item : initial.object("SwitchParams").list("arSwitchAssoc").items()) {
        step.values.push_back(item.field("ulSwitchAssoc"));
    }
    const auto found = std::ranges::find(switching.values, value);
    step.index = static_cast<std::size_t>(found - switching.values.begin());
    if (found == switching.values.end() || step.values.size() != switching.values.size()) {
        step.index = step.values.size();  // shown as playing nothing
        return std::nullopt;
    }
    return step.index;
}

// A clip: its source from the begin trim, at fPlayAt of the segment, to
// the end trim; an end trim past the source repeats it. Its fades are
// linear; volume and filter curves aren't applied.
std::optional<double> Picker::music_clip(const wwiser::Object& track, const MusicTrackInfo& info, std::size_t index,
                                         double at) {
    const MusicClip& clip = info.clips[index];
    if (clip.event_id != 0 || pick_.voices.size() >= kMaxVoices) {
        return std::nullopt;
    }
    const auto sources = wwiser::Hierarchy::sources(track);
    const auto source = std::ranges::find(sources, clip.source_id, &wwiser::MediaRef::source_id);
    const auto seconds = source != sources.end() ? media_length_(clip.source_id) : std::nullopt;
    if (!seconds) {
        return std::nullopt;
    }
    Voice voice;
    voice.sound = &track;
    voice.media = *source;
    voice.start = at;
    apply_props(track, voice);
    const double rate = std::exp2(voice.pitch_cents / 1200.0);
    const double source_seconds = *seconds > 0                ? *seconds
                                  : clip.source_duration > 0 ? clip.source_duration / 1000.0
                                                              : kUnknownLength;
    voice.length = source_seconds / rate;
    const double duration = clip.source_duration > 0 ? clip.source_duration / 1000.0 : source_seconds;
    const double begin = std::max(clip.begin_trim, 0.0) / 1000.0;
    const double clip_seconds = duration + clip.end_trim / 1000.0 - begin;
    double heard = clip_seconds / rate;
    for (const ClipAutomation& automation : info.automation) {
        const bool in = automation.type == ClipAutomationType::FadeIn;
        if (automation.clip != index || (!in && automation.type != ClipAutomationType::FadeOut)) {
            continue;
        }
        if (const auto fade = clip_fade(automation, clip_seconds)) {
            (in ? voice.fade_in : voice.fade_out) = std::max(fade->seconds, 0.0) / rate;
            (in ? voice.fade_in_shape : voice.fade_out_shape) = fade->shape;
        }
    }
    voice.start += clip.play_at / 1000.0 + begin / rate;
    voice.offset = std::fmod(begin / rate, voice.length);
    if (voice.start < at) {  // starts before the segment: heard from its start
        const double early = at - voice.start;
        voice.offset = std::fmod(voice.offset + early, voice.length);
        voice.fade_in = std::max(voice.fade_in - early, 0.0);
        heard -= early;
        voice.start = at;
    }
    if (heard <= 0) {
        return std::nullopt;
    }
    voice.end = voice.start + heard;
    voice.plays = std::max(1, static_cast<int>(std::ceil((voice.offset + heard) / voice.length - kTimeTolerance)));
    pick_.voices.push_back(voice);
    return voice.end;
}

}  // namespace wq::pick_detail
