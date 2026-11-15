// The Picker in music tracks: sub-tracks and clips.

#include "core/event_picker.h"

#include "core/bank_view.h"
#include "core/music.h"
#include "core/states.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <cmath>


namespace wq::pick_detail {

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
    for (const MusicClip& clip : info.clips) {
        if (info.type == MusicTrackType::Normal || clip.sub_track == *sub_track) {
            end = later(end, music_clip(track, clip, at));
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
// the end trim; an end trim past the source repeats it.
std::optional<double> Picker::music_clip(const wwiser::Object& track, const MusicClip& clip, double at) {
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
    double heard = (duration + clip.end_trim / 1000.0 - begin) / rate;
    voice.start += clip.play_at / 1000.0 + begin / rate;
    voice.offset = std::fmod(begin / rate, voice.length);
    if (voice.start < at) {  // starts before the segment: heard from its start
        const double early = at - voice.start;
        voice.offset = std::fmod(voice.offset + early, voice.length);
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
