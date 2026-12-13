// The Picker in music: segments, tracks with their sub-tracks and clips, and
// the changes transitions make to the voices laid.

#include "core/event_picker.h"

#include "core/bank_view.h"
#include "core/music.h"
#include "core/music_sync.h"
#include "core/states.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wq::pick_detail {

namespace {

constexpr double kSilentSeconds = 1e-6;

bool is_music(const wwiser::Object& object) {
    return object.name().starts_with("CAkMusic");
}

// Plays enough for the voice to reach its end from its offset.
void cover_end(Voice& voice) {
    if (voice.end && voice.length > 0) {
        const double heard = *voice.end - voice.start;
        voice.plays = std::max(voice.plays, plays_to(voice, voice.offset + heard));
    }
}

}  // namespace

bool silent(const Voice& voice) {
    return voice.stop() <= voice.start + kSilentSeconds;
}

int plays_to(const Voice& voice, double seconds) {
    return 1 + static_cast<int>(std::ceil((seconds - voice.first_round_end()) / voice.period() - kTimeTolerance));
}

void start_voice_at(Voice& voice, double time) {
    if (time <= voice.start) {
        return;
    }
    const double stop = voice.stop();
    if (time >= stop) {
        voice.end = voice.start;
        return;
    }
    const double early = time - voice.start;
    if (voice.source_loop) {
        voice.offset += early;
    } else if (voice.length > 0) {
        voice.offset = std::fmod(voice.offset + early, voice.length);
    }
    voice.fade_in = std::max(voice.fade_in - early, 0.0);
    voice.start = time;
    voice.end = stop;
    cover_end(voice);
}

void end_voice_at(Voice& voice, double time) {
    if (time >= voice.stop()) {
        return;
    }
    voice.end = std::max(time, voice.start);
    voice.fade_out = 0;  // its own fade was before the old end
}

void fade_voice_out(Voice& voice, double begin, double seconds, CurveShape shape) {
    if (seconds <= 0) {
        end_voice_at(voice, begin);
        return;
    }
    end_voice_at(voice, begin + seconds);
    if (silent(voice) || voice.stop() <= begin) {
        return;
    }
    voice.fade_out = std::max(voice.fade_out, voice.stop() - std::max(begin, voice.start));
    voice.fade_out_shape = shape;
}

void fade_voice_in(Voice& voice, double begin, double seconds, CurveShape shape) {
    start_voice_at(voice, begin);
    if (seconds <= 0 || silent(voice) || voice.start >= begin + seconds) {
        return;
    }
    voice.fade_in = std::max(voice.fade_in, begin + seconds - voice.start);
    voice.fade_in_shape = shape;
}

void Picker::drop_silent_voices() {
    std::erase_if(pick_.voices, silent);
}

// A segment: its tracks together from where its 0 ms goes. Laid by a
// transition or a stinger, the cue its entry asks for goes on the entry time.
std::optional<double> Picker::music_segment(const wwiser::Object& segment, int depth, double at) {
    const MusicSegmentInfo info = read_music_segment(initial_values(segment));
    const std::optional<SegmentEntry> entry = std::exchange(entry_, std::nullopt);
    const double start = entry ? entry->time - entry_offset(segment, info, *entry) / 1000.0 : at;
    SegmentPlay play{&segment, start, info, music_meter(segment), pick_.voices.size(), 0, laying_stinger_};
    const auto end = together(segment, PickStep::Way::Together, depth, start);
    play.end_voice = pick_.voices.size();
    if (entry) {
        enter_segment(play, *entry);
    }
    collect_triggers(segment);
    segments_.push_back(std::move(play));
    return end;
}

// Ms from the start of the segment to the cue the entry starts at.
double Picker::entry_offset(const wwiser::Object& segment, const MusicSegmentInfo& info, const SegmentEntry& entry) {
    if (static_cast<MusicEntry>(entry.entry_type) == MusicEntry::SameTime) {
        const double position = entry_cue_ms(info) + entry.same_time * 1000.0;
        return position < exit_cue_ms(info) ? position : entry_cue_ms(info);
    }
    if (static_cast<MusicEntry>(entry.entry_type) == MusicEntry::LastExitTime) {
        const auto last = last_music_exit_ms_.find(&segment);
        return last != last_music_exit_ms_.end() ? last->second : entry_cue_ms(info);
    }
    const std::vector<double> cues = entry_cues_ms(info, entry.entry_type, entry.cue_filter);
    if (cues.size() == 1) {
        return cues.front();
    }
    return cues[std::uniform_int_distribution<std::size_t>(0, cues.size() - 1)(memory_.random)];
}

// A destination starts on the entry time: what it has before is heard only
// with its pre-entry or a fade-in that starts earlier (a negative offset
// from the entry time).
void Picker::enter_segment(const SegmentPlay& play, const SegmentEntry& entry) {
    const double fade = static_cast<double>(entry.fade_in.time_ms) / 1000.0;
    const double begin = entry.time + static_cast<double>(entry.fade_in.offset_ms) / 1000.0;
    const double first_heard = fade > 0 ? std::min(begin, entry.time) : entry.time;
    for (std::size_t i = play.first_voice; i < play.end_voice; ++i) {
        Voice& voice = pick_.voices[i];
        if (!entry.pre_entry) {
            start_voice_at(voice, first_heard);
        }
        if (fade > 0) {
            fade_voice_in(voice, begin, fade, entry.fade_in.shape);
        }
    }
}

// Tempo and grid: of the object, else of the nearest music object above
// that sets them.
MusicMeter Picker::music_meter(const wwiser::Object& object) const {
    int levels = 0;
    for (const wwiser::Object* node = &object; node && is_music(*node) && levels < kMaxDepth;
         node = hierarchy_.parent(*node), ++levels) {
        const MusicMeter meter = read_music_meter(music_node_params(initial_values(*node)));
        if (meter.own) {
            return meter;
        }
    }
    return {};
}

// The triggers the stingers of the segment and the music above it answer.
void Picker::collect_triggers(const wwiser::Object& segment) {
    int levels = 0;
    for (const wwiser::Object* node = &segment; node && is_music(*node) && levels < kMaxDepth;
         node = hierarchy_.parent(*node), ++levels) {
        for (const MusicStinger& stinger : read_music_stingers(music_node_params(initial_values(*node)))) {
            if (stinger.trigger_id != 0 &&
                std::ranges::find(pick_.triggers, stinger.trigger_id) == pick_.triggers.end()) {
                pick_.triggers.push_back(stinger.trigger_id);
            }
        }
    }
}

// A music track: the clips of its sub-track at their places in the
// segment. A random or sequence track plays one sub-track, maybe an empty
// one; a switch track the sub-track of the value of its group.
std::optional<double> Picker::music_track(const wwiser::Object& track, int depth, double at) {
    const NodeView initial = initial_values(track);
    const MusicTrackInfo info = read_music_track(initial);
    const auto sub_track = choose_sub_track(track, initial, info, depth);
    if (info.type == MusicTrackType::Switch && info.switching && follows_changes()) {
        return switch_track(track, info, at);
    }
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

// A switch track while the game changes its group: each sub-track from the
// sync point of the change that chose it (in the segment of the track, which
// starts at `at`), the one before fading out by the source fade of the track
// (TransParams), the new one coming in by the destination fade.
std::optional<double> Picker::switch_track(const wwiser::Object& track, const MusicTrackInfo& info, double at) {
    const TrackSwitch& switching = *info.switching;
    const wwiser::Object* segment = hierarchy_.parent(track);
    const MusicSegmentInfo segment_info = segment ? read_music_segment(initial_values(*segment)) : MusicSegmentInfo{};
    const MusicMeter meter = segment ? music_meter(*segment) : MusicMeter{};
    const auto sub_track_of = [&](std::optional<std::int64_t> value) -> std::optional<std::size_t> {
        const auto found = std::ranges::find(switching.values, value.value_or(switching.default_value));
        if (found == switching.values.end()) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(found - switching.values.begin());
    };
    struct Span {
        double from = 0;
        std::optional<std::size_t> sub_track;
    };
    std::vector<Span> spans{{at, sub_track_of(group_value_at(switching.state, switching.group_id, at))}};
    for (const GroupChange& change : group_changes(switching.state, switching.group_id, at)) {
        const auto ms =
            next_sync_ms(segment_info, meter, switching.sync_type, switching.cue_filter, (change.at - at) * 1000.0);
        if (!ms) {
            break;  // past the exit cue, or the track never changes
        }
        const double time = std::max(at + *ms / 1000.0, change.at);
        const auto sub_track = sub_track_of(change.to);
        if (time <= spans.back().from + kTimeTolerance) {
            spans.back().sub_track = sub_track;  // a later change on the same sync point wins
        } else if (sub_track != spans.back().sub_track) {
            spans.push_back({time, sub_track});
        }
        if (spans.size() > 1 && spans[spans.size() - 2].sub_track == spans.back().sub_track) {
            spans.pop_back();
        }
    }
    const std::size_t first_voice = pick_.voices.size();
    const auto ms_seconds = [](std::int64_t ms) { return static_cast<double>(ms) / 1000.0; };
    const MusicFade& in = switching.destination_fade;
    const MusicFade& out = switching.source_fade;
    for (std::size_t s = 0; s < spans.size(); ++s) {
        if (!spans[s].sub_track) {
            continue;
        }
        const std::size_t from = pick_.voices.size();
        for (std::size_t i = 0; i < info.clips.size(); ++i) {
            if (info.clips[i].sub_track == *spans[s].sub_track) {
                music_clip(track, info, i, at);
            }
        }
        for (std::size_t v = from; v < pick_.voices.size(); ++v) {
            Voice& voice = pick_.voices[v];
            if (s > 0) {
                const double fade = ms_seconds(in.time_ms);
                const double begin = spans[s].from + ms_seconds(in.offset_ms);
                start_voice_at(voice, fade > 0 ? std::min(begin, spans[s].from) : spans[s].from);
                fade_voice_in(voice, begin, fade, in.shape);
            }
            if (s + 1 < spans.size()) {
                fade_voice_out(voice, spans[s + 1].from - ms_seconds(out.offset_ms), ms_seconds(out.time_ms),
                               out.shape);
            }
        }
    }
    std::optional<double> end;
    for (std::size_t v = first_voice; v < pick_.voices.size(); ++v) {
        if (!silent(pick_.voices[v])) {
            end = later(end, pick_.voices[v].stop());
        }
    }
    return end;
}

// A clip: its source from the begin trim, at fPlayAt of the segment, to
// the end trim; an end trim past the source repeats it. With its fades and
// its volume and filter automation.
std::optional<double> Picker::music_clip(const wwiser::Object& track, const MusicTrackInfo& info, std::size_t index,
                                         double at) {
    const MusicClip& clip = info.clips[index];
    if (clip.event_id != 0 || pick_.voices.size() >= kMaxVoices) {
        return std::nullopt;
    }
    const auto sources = wwiser::Hierarchy::sources(track);
    const auto source = std::ranges::find(sources, clip.source_id, &wwiser::MediaRef::source_id);
    const auto time = source != sources.end() ? media_length_(clip.source_id) : std::nullopt;
    const auto seconds = time ? std::optional<double>(time->seconds) : std::nullopt;
    if (!seconds) {
        return std::nullopt;
    }
    Voice voice;
    voice.sound = &track;
    voice.media = *source;
    voice.start = at;
    apply_props(track, voice);
    // Loop of a track only lets its source repeat: the clip's end says how long.
    voice.infinite = false;
    voice.plays = 1;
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
    for (const ClipAutomation& automation : info.automation) {
        if (automation.clip != index) {
            continue;
        }
        Curve* curve = nullptr;
        switch (automation.type) {
            case ClipAutomationType::Volume: curve = &voice.volume; break;
            case ClipAutomationType::Lowpass: curve = &voice.filters.lowpass.clip; break;
            case ClipAutomationType::Highpass: curve = &voice.filters.highpass.clip; break;
            default: continue;
        }
        *curve = automation.curve;
        for (CurvePoint& point : curve->points) {
            point.x = voice.start + point.x / rate;  // from the clip start, at its pitch
        }
    }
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
