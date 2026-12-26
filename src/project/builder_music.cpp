#include "core/music.h"
#include "project/curves.h"
#include "project/project_builder.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <optional>
#include <utility>

// The Interactive Music Hierarchy: music tracks with their clips, segments
// with cues, playlist and switch containers with their transition rules.
// The common settings of the objects (bus, volume, positioning, RTPCs) are
// written by audio_object like for sounds.

namespace wq::project {
namespace {

constexpr std::int64_t kAnyObject = -1;  // a transition rule from or to any object
constexpr double kDefaultSegmentEnd = 4000;
constexpr double kMsPerSecond = 1000;
constexpr double kResampledMs = 1;  // a WAV and its source differ less after resampling

void set_int16(ProjectObject& out, std::string name, std::int64_t value) {
    set_int(out, std::move(name), PropType::Int16, value);
}

// ------------------------------------------------------------------ meter

// The preset whose length at that tempo is the bank's grid period.
// Wwise 2019.2 and 2023.1 authoring grid conversion: quarter notes are tempo-based,
// while beats and bars also depend on the time signature denominator.
std::optional<std::int64_t> grid_preset(const MusicMeter& meter) {
    if (meter.tempo <= 0 || meter.beat_value <= 0 || meter.beats_per_bar <= 0) {
        return std::nullopt;
    }
    const double quarter = 60000.0 / meter.tempo;
    const double beat = quarter * 4 / static_cast<double>(meter.beat_value);
    const double bar = beat * static_cast<double>(meter.beats_per_bar);
    const std::array lengths{
        4 * bar, 2 * bar, bar, beat,
        4 * quarter, 2 * quarter, quarter, quarter / 2,
        4 * quarter / 3, 2 * quarter / 3, quarter / 3,
        3 * quarter, 1.5 * quarter, 0.75 * quarter,
        quarter / 4, quarter / 6, 0.375 * quarter,
        quarter / 8, quarter / 12, 0.1875 * quarter,
    };
    for (std::size_t index = 0; index < lengths.size(); ++index) {
        const double length = lengths[index];
        if (std::abs(length - meter.grid_period_ms) <= 1e-6 * std::max(1.0, length)) {
            return 50 + static_cast<std::int64_t>(index);
        }
    }
    return std::nullopt;
}

// ------------------------------------------------------------------ clips

// Wwise stores Constant before S-Curve in the authoring enum for clip fades.
std::int64_t fade_shape(CurveShape shape) {
    if (shape == CurveShape::Constant) {
        return 5;
    }
    const auto value = static_cast<std::int64_t>(shape);
    return value >= static_cast<std::int64_t>(CurveShape::SCurve) ? value + 1 : value;
}

std::string_view curve_property(ClipAutomationType type) {
    switch (type) {
        case ClipAutomationType::Volume: return "Volume";
        case ClipAutomationType::Lowpass: return "Lowpass";
        case ClipAutomationType::Highpass: return "Highpass";
        default: return {};
    }
}

constexpr double kPointGapSeconds = 0.001;

// The authoring tool moves a point of a clip curve that is closer than 1 ms
// to the one before it (CurvePointMoved). Points near the clip edges come
// that close when the edges move to the length of the WAV: the ones next
// to the edges go 1 ms from them, as they were in the original project.
bool points_too_close(double left, double right) {
    return right - left < kPointGapSeconds ||
           static_cast<float>(right) - static_cast<float>(left) < static_cast<float>(kPointGapSeconds);
}

double step_left(double right) {
    double left = right - kPointGapSeconds;
    while (points_too_close(left, right)) {
        left -= 1e-5;
    }
    return left;
}

double step_right(double left) {
    double right = left + kPointGapSeconds;
    while (points_too_close(left, right)) {
        right += 1e-5;
    }
    return right;
}

void keep_points_apart(std::vector<CurvePoint>& points) {
    for (std::size_t i = points.size(); i > 1 && points_too_close(points[i - 2].x, points[i - 1].x); --i) {
        points[i - 2].x = step_left(points[i - 1].x);
    }
    for (std::size_t i = 1; i < points.size() && points_too_close(points[i - 1].x, points[i].x); ++i) {
        points[i].x = step_right(points[i - 1].x);
    }
}

// Extend the boundary values to the clip edges so Authoring does not add
// points on load. A point within 1 ms of an edge can be moved there directly.
void fit_points(std::vector<CurvePoint>& points, double begin, double end) {
    if (points.empty()) {
        return;
    }
    for (CurvePoint& point : points) {
        point.x = std::clamp(point.x, begin, end);
    }
    if (points.front().x - begin < kPointGapSeconds) {
        points.front().x = begin;
    } else {
        points.insert(points.begin(), {begin, points.front().y, CurveShape::Constant});
    }
    if (end - points.back().x < kPointGapSeconds) {
        points.back().x = end;
    } else {
        points.back().shape = CurveShape::Constant;
        points.push_back({end, points.back().y, CurveShape::Linear});
    }
    keep_points_apart(points);
}

// The part of the source a clip plays, in ms from the start of the source.
struct ClipSpan {
    double begin = 0;
    double end = 0;
};

// Wwise Authoring rounds clip curve endpoints to 1e-5 s (0.01 ms) and
// warns (MusicClipCurveAdjusted) when an endpoint sits on an exact .xxxx5
// half-step (>= 5e-6 s from the rounded edge).
double clip_curve_edge(double ms) {
    return std::round(ms * 100.0) / 1e5;
}

void apply_clip_automation(const ClipAutomation& automation, const ClipSpan& span, ProjectObject& clip,
                           XmlElement*& curves) {
    if (automation.type == ClipAutomationType::FadeIn || automation.type == ClipAutomationType::FadeOut) {
        const std::optional<ClipFade> fade = clip_fade(automation, (span.end - span.begin) / kMsPerSecond);
        if (!fade) {
            return;
        }
        const bool in = automation.type == ClipAutomationType::FadeIn;
        // The fade length in ms, though its curve counts seconds.
        set_real(clip, in ? "FadeInDuration" : "FadeOutDuration", fade->seconds * kMsPerSecond);
        set_int16(clip, in ? "FadeInShape" : "FadeOutShape", fade_shape(fade->shape));
        return;
    }
    const std::string_view property = curve_property(automation.type);
    if (curves == nullptr) {
        curves = &clip.section("PropertyCurveList");
    }
    const Guid id = Guid::from_key(std::format("clip-curve:{}:{}", clip.id().text(), property));
    // The bank counts X in seconds from the clip start, the project from the
    // start of the source. Filter curves of clips have no filter flag: with
    // it the authoring tool rounds them to integers. Points outside the clip
    // or not reaching its edges get MusicClipCurveAdjusted.
    const double begin = clip_curve_edge(span.begin);
    const double end = std::max(begin, clip_curve_edge(span.end));
    Curve curve = automation.curve;
    for (CurvePoint& point : curve.points) {
        point.x += begin;
    }
    fit_points(curve.points, begin, end);
    curves->add("PropertyCurve")
        .attr("PropertyName", std::string(property))
        .add(curve_xml(curve, "", curve_flags(curve.scaling, false), id));
}

// A place in a source that loops (trims past its end count whole loops),
// moved from the original length to the length of the written WAV: a little
// shorter when the conversion resampled it. Else the authoring tool sees other loops.
double looped_position(double position, double original, double written) {
    if (original <= 0 || written <= 0) {
        return position;
    }
    const double loops = std::floor(position / original);
    return loops * written + std::min(position - loops * original, written);
}

// ------------------------------------------------------------------ transitions

XmlElement fade_xml(const MusicFade& fade, std::int64_t type, const Guid& id) {
    ProjectObject out("MusicFade", "", id);
    if (fade.shape != CurveShape::Linear) {
        set_int16(out, "FadeCurve", static_cast<std::int64_t>(fade.shape));
    }
    if (fade.offset_ms != 0) {
        set_real(out, "FadeOffset", static_cast<double>(fade.offset_ms) / kMsPerSecond);
    }
    if (fade.time_ms != 0) {
        set_real(out, "FadeTime", static_cast<double>(fade.time_ms) / kMsPerSecond);
    }
    if (type != 0) {
        set_int16(out, "FadeType", type);
    }
    return out.to_xml();
}

constexpr std::int64_t kFadeIn = 0;
constexpr std::int64_t kFadeOut = 1;

// A fade of a rule: its Enable* flag on the rule and the MusicFade in its TransitionInfo.
void add_fade(const MusicFade& fade, std::string_view enable, std::string_view element, std::int64_t type,
              ProjectObject& rule, XmlElement& info) {
    if (fade.time_ms == 0) {
        return;
    }
    set_flag(rule, std::string(enable), true);
    const Guid id = Guid::from_key(std::format("fade:{}:{}", rule.id().text(), element));
    info.add(std::string(element)).add(fade_xml(fade, type, id));
}

// The root folder of the transition rules of a music object.
ProjectObject transition_folder(std::int64_t id) {
    ProjectObject root("MusicTransition", "Root", Guid::from_key(std::format("transition-root:{}", id)));
    set_flag(root, "IsFolder", true);
    return root;
}

void add_transition_list(ProjectObject root, ProjectObject& out) {
    root.section("TransitionInfo");
    out.section("TransitionList").add(root.to_xml());
}

}  // namespace

// ------------------------------------------------------------------ objects

void ProjectBuilder::apply_music(const wwiser::Object& obj, const NodeView& initial, ProjectObject& out) {
    const std::int64_t id = *wwiser::Hierarchy::id(obj);
    const std::string_view type = obj.name();
    if (type == "CAkMusicTrack") {
        apply_music_track(obj, initial, out);
        return;
    }
    apply_music_meter(id, initial, out);
    // Sections in the order of the schema: transitions, stingers, then cues,
    // the playlist or the decision tree.
    if (type == "CAkMusicSegment") {
        apply_stingers(initial, out);
        apply_music_segment(initial, out);
        return;
    }
    apply_transitions(id, initial, out);
    apply_stingers(initial, out);
    if (type == "CAkMusicRanSeqCntr") {
        apply_music_playlist(id, initial, out);
    } else {
        apply_music_switch(id, initial, out);
    }
}

// <StingerList>: the segment each trigger plays over this object's music.
// PlaySegmentAt keeps the bank's AkSyncType values.
void ProjectBuilder::apply_stingers(const NodeView& initial, ProjectObject& out) {
    const std::vector<MusicStinger> stingers = read_music_stingers(music_node_params(initial));
    const bool modern = options_.version == ProjectVersion::Wwise2023_1;
    XmlElement* modern_stingers = nullptr;
    for (std::size_t i = 0; i < stingers.size(); ++i) {
        const MusicStinger& stinger = stingers[i];
        const std::optional<ObjectRef> trigger = trigger_ref(stinger.trigger_id);
        if (!trigger) {
            note(Text::ExportStingerNoTrigger);
            continue;
        }
        ProjectObject item("MusicStinger", "", Guid::from_key(std::format("stinger:{}:{}", out.id().text(), i)));
        if (stinger.sync_type != 0) {
            set_int16(item, "PlaySegmentAt", stinger.sync_type);
        }
        if (stinger.cue_filter != 0) {
            item.set("CustomCueMatchName", PropType::String, cue_name(stinger.cue_filter));
        }
        if (stinger.dont_repeat_ms != 0) {
            set_real(item, "DontPlayAgainTime", static_cast<double>(stinger.dont_repeat_ms) / kMsPerSecond);
        }
        if (stinger.segment_look_ahead != 1) {
            set_int16(item, "NumSegmentAdvance", stinger.segment_look_ahead);
        }
        if (modern) {
            item.reference("Trigger", *trigger);
        } else {
            item.section("TriggerRef") = object_ref(*trigger, "TriggerRef");
        }
        if (stinger.segment_id != 0) {
            if (const auto segment = audio_ref(stinger.segment_id)) {
                if (modern) {
                    item.reference("Segment", *segment);
                } else {
                    item.section("SegmentRef") = object_ref({segment->name, segment->id, std::nullopt}, "SegmentRef");
                }
            } else {
                note(Text::ExportStingerSegmentNotFound);
            }
        }
        if (modern) {
            if (modern_stingers == nullptr) {
                modern_stingers = &out.section("ObjectLists").add("ObjectList").attr("Name", "Stingers");
            }
            modern_stingers->add("Reference").add("Local").add(item.to_xml());
        } else {
            out.section("StingerList").add(item.to_xml());
        }
    }
}

void ProjectBuilder::apply_music_meter(std::int64_t id, const NodeView& initial, ProjectObject& out) {
    const MusicMeter meter = read_music_meter(music_node_params(initial));
    if (!meter.own) {
        return;
    }
    // Top-level objects always have their own tempo; the others override.
    if (parent_.contains(id)) {
        set_flag(out, "OverrideClockSettings", true);
    }
    if (meter.tempo != 120) {
        set_real(out, "Tempo", meter.tempo);
    }
    if (meter.beats_per_bar != 4) {
        set_int16(out, "TimeSignatureUpper", meter.beats_per_bar);
    }
    if (meter.beat_value != 4) {
        set_int16(out, "TimeSignatureLower", meter.beat_value);
    }
    const auto preset = grid_preset(meter);
    if (preset) {
        if (*preset != 50) {
            set_int16(out, "GridFrequencyPreset", *preset);
        }
    } else {
        note(Text::ExportMusicGrid);
    }
    if (meter.grid_offset_ms != 0) {
        set_int16(out, "GridOffsetPreset", 1);  // custom
        set_real(out, "GridOffsetCustom", meter.grid_offset_ms);
    }
}

void ProjectBuilder::apply_music_track(const wwiser::Object& obj, const NodeView& initial, ProjectObject& out) {
    const std::int64_t id = *wwiser::Hierarchy::id(obj);
    const MusicTrackInfo track = read_music_track(initial);
    if (track.type != MusicTrackType::Normal) {
        set_int16(out, "MusicTrackType", static_cast<std::int64_t>(track.type));
    }
    if (track.look_ahead_ms != 100) {
        out.set("LookAheadTime", PropType::Int16, track.look_ahead_ms, true);
    }

    const std::vector<wwiser::MediaRef> sources = wwiser::Hierarchy::sources(obj);
    if (!sources.empty()) {
        apply_media_settings(sources.front(), out);
    }
    // A .wem may be listed more than once: sources sharing their media, the
    // n-th clip of that .wem plays the n-th source (the last one if fewer).
    std::map<std::int64_t, std::vector<std::size_t>> by_media;  // .wem -> indexes in the children
    for (const wwiser::MediaRef& source : sources) {
        std::vector<std::size_t>& copies = by_media[source.source_id];
        copies.push_back(out.children().size());
        add_source(out, {id, source.source_id, "SFX", obj.root().bank_name(), 0, true, copies.size() - 1});
    }
    std::map<std::int64_t, std::size_t> clips_of_media;
    const auto source_object = [&](std::int64_t media_id) -> const ProjectObject* {
        const auto it = by_media.find(media_id);
        if (it == by_media.end()) {
            return nullptr;
        }
        const std::size_t nth = std::min(clips_of_media[media_id]++, it->second.size() - 1);
        return &out.children()[it->second[nth]];
    };

    // Sub-tracks in order; random and sequence tracks may keep empty ones.
    // A track has at least one: the authoring tool refuses an empty SequenceList (a track
    // without clips has none in the bank).
    std::size_t sub_tracks = std::max<std::size_t>(track.sub_tracks, 1);
    for (const MusicClip& clip : track.clips) {
        sub_tracks = std::max(sub_tracks, clip.sub_track + 1);
    }
    std::vector<ProjectObject> sequences;
    for (std::size_t i = 0; i < sub_tracks; ++i) {
        sequences.emplace_back("MusicTrackSequence", "",
                               Guid::ranked(std::format("track-sequence:{}:{}", id, i), static_cast<std::uint16_t>(i)));
    }
    for (std::size_t index = 0; index < track.clips.size(); ++index) {
        const MusicClip& clip = track.clips[index];
        if (clip.event_id != 0) {
            // An event cue: posts the event when the track reaches it.
            const std::optional<ObjectRef> event = event_ref(clip.event_id);
            if (!event) {
                note(Text::ExportEventCueNotFound);
                continue;
            }
            ProjectObject cue("MusicEventCue", "", Guid::from_key(std::format("clip:{}:{}", id, index)));
            if (clip.play_at != 0) {
                set_real(cue, "PlayAt", clip.play_at);
            }
            cue.reference("PostEventTarget", *event);
            sequences[clip.sub_track].section("ClipList").add(cue.to_xml());
            continue;
        }
        const ProjectObject* source = source_object(clip.source_id);
        if (source == nullptr) {
            note(Text::ExportClipNoSource);
            continue;
        }
        ProjectObject out_clip("MusicClip", source->name(), Guid::from_key(std::format("clip:{}:{}", id, index)));
        if (clip.play_at != 0) {
            set_real(out_clip, "PlayAt", clip.play_at);
        }
        // The project keeps the end from the start of the source. A .wem
        // longer than the source of the bank by more than resampling gives
        // is another file than the bank knew: the clip keeps the bank's times.
        double written = media_duration_ms(clip.source_id).value_or(clip.source_duration);
        if (written > clip.source_duration + kResampledMs) {
            written = clip.source_duration;
        }
        const double begin = looped_position(clip.begin_trim, clip.source_duration, written);
        const double end = looped_position(clip.source_duration + clip.end_trim, clip.source_duration, written);
        if (begin != 0) {
            set_real(out_clip, "BeginTrimOffset", begin);
        }
        set_real(out_clip, "EndTrimOffset", end);
        out_clip.section("AudioSourceRef") = object_ref({source->name(), source->id(), std::nullopt}, "AudioSourceRef");
        XmlElement* curves = nullptr;
        for (const ClipAutomation& automation : track.automation) {
            if (automation.clip == index) {
                apply_clip_automation(automation, {begin, end}, out_clip, curves);
            }
        }
        sequences[clip.sub_track].section("ClipList").add(out_clip.to_xml());
    }

    // Tracks have the root folder of transitions: switch tracks keep their
    // one rule in it, then each sub-track names its switch.
    ProjectObject root = transition_folder(id);
    if (track.switching) {
        root.add_child(track_transition(id, *track.switching));
    }
    add_transition_list(std::move(root), out);
    if (track.switching) {
        apply_track_switch(*track.switching, sequences, out);
    }
    XmlElement& list = out.section("SequenceList");
    for (const ProjectObject& sequence : sequences) {
        list.add(sequence.to_xml());
    }
}

void ProjectBuilder::apply_music_segment(const NodeView& initial, ProjectObject& out) {
    const MusicSegmentInfo segment = read_music_segment(initial);
    if (segment.duration_ms != kDefaultSegmentEnd) {
        set_real(out, "EndPosition", segment.duration_ms);
    }
    XmlElement& list = out.section("CueList");
    for (std::size_t i = 0; i < segment.cues.size(); ++i) {
        const MusicCue& cue = segment.cues[i];
        const bool entry = cue.id == entry_cue_id();
        const bool exit = cue.id == exit_cue_id();
        // A custom cue may have no name (its id is then 0).
        std::string name = entry ? "Entry Cue" : exit ? "Exit Cue" : cue.name;
        ProjectObject out_cue("MusicCue", std::move(name), Guid::from_key(std::format("cue:{}:{}", out.id().text(), i)));
        if (!entry) {
            set_int16(out_cue, "CueType", exit ? 1 : 2);
        }
        if (cue.position_ms != 0) {
            set_real(out_cue, "TimeMs", cue.position_ms);
        }
        list.add(out_cue.to_xml());
    }
}

void ProjectBuilder::apply_music_playlist(std::int64_t id, const NodeView& initial, ProjectObject& out) {
    const std::optional<PlaylistItem> root = read_music_playlist(initial);
    if (!root) {
        return;
    }
    if (std::optional<ProjectObject> item = playlist_object(id, *root, 0)) {
        out.section("Playlist").add(item->to_xml());
    }
}

std::optional<ProjectObject> ProjectBuilder::playlist_object(std::int64_t container, const PlaylistItem& item,
                                                           int depth) {
    ProjectObject out("MusicPlaylistItem", "", Guid::from_key(std::format("playlist-item:{}:{}", container, item.id)),
                    static_cast<std::uint32_t>(item.id));
    const bool segment = item.segment_id != 0;
    std::optional<ObjectRef> segment_ref;
    if (segment) {
        segment_ref = child_ref(container, item.segment_id);
        if (!segment_ref) {
            note(Text::ExportPlaylistSegmentNotFound);
            return std::nullopt;
        }
        set_int16(out, "PlaylistItemType", 1);
    } else {
        if (item.mode != PlaylistMode::ContinuousSequence && item.mode != PlaylistMode::None) {
            set_int16(out, "PlayMode", static_cast<std::int64_t>(item.mode));
        }
        if (item.shuffle) {
            set_int16(out, "NormalOrShuffle", 0);
        }
        if (item.avoid_repeat != 1) {
            out.set("RandomAvoidRepeatingCount", PropType::Int32, item.avoid_repeat);
        }
    }
    if (item.loop != 1) {
        set_int16(out, "LoopCount", item.loop);
    }
    if (item.loop_min != 0 || item.loop_max != 0) {
        const Modifier modifier{Guid::from_key(std::format("modifier:{}:LoopCount", out.id().text())),
                                static_cast<double>(item.loop_min), static_cast<double>(item.loop_max)};
        out.set_modifier("LoopCount", PropType::Int16, item.loop, false, modifier);
    }
    if (item.weight != 50) {
        set_real(out, "Weight", item.weight, true);
    }
    for (const PlaylistItem& child : item.children) {
        if (depth >= 64) {
            break;
        }
        if (std::optional<ProjectObject> child_object = playlist_object(container, child, depth + 1)) {
            out.add_child(std::move(*child_object));
        }
    }
    if (segment_ref) {
        if (options_.version == ProjectVersion::Wwise2023_1) {
            out.reference("Segment", *segment_ref);
        } else {
            out.section("SegmentRef") = object_ref({segment_ref->name, segment_ref->id, std::nullopt}, "SegmentRef");
        }
    }
    return out;
}

void ProjectBuilder::apply_music_switch(std::int64_t id, const NodeView& initial, ProjectObject& out) {
    if (initial.integer_or("bIsContinuePlayback", 1) == 0) {
        set_flag(out, "ContinuePlay", false);
    }
    const DecisionTree tree = read_decision_tree(initial);
    if (tree.mode != 0) {
        set_int16(out, "Mode", tree.mode);
    }
    // Depth 0: no group decides, the tree is only its root.
    if (!tree.arguments.empty()) {
        const auto child = [this, id](std::int64_t node) { return child_ref(id, node); };
        apply_decision_tree(tree, child, Text::ExportOwnerMusicSwitch, out);
    }
}

// The groups in <ArgumentList>, one <Entry> per leaf: its values in <Path>
// (the group itself for "any value"), then the object that plays.
void ProjectBuilder::apply_decision_tree(const DecisionTree& tree, const TargetResolver& target_of,
                                         Text owner, ProjectObject& out) {
    std::vector<ObjectRef> groups;
    for (const DecisionArgument& argument : tree.arguments) {
        const std::optional<ObjectRef> group = group_ref(argument.group_id, argument.state);
        if (!group) {
            note(Text::ExportDecisionGroupNotFound, localized(owner));
            return;
        }
        groups.push_back(*group);
    }
    const bool modern = options_.version == ProjectVersion::Wwise2023_1;
    XmlElement& arguments =
        modern ? out.section("ObjectLists").add("ObjectList").attr("Name", "Arguments") : out.section("ArgumentList");
    for (const ObjectRef& group : groups) {
        if (modern) {
            arguments.add("Reference").add(object_ref(group));
        } else {
            arguments.add(object_ref(group, "ArgumentRef"));
        }
    }
    XmlElement& entries =
        modern ? out.section("ObjectLists").add("ObjectList").attr("Name", "Entries") : out.section("EntryList");
    std::size_t index = 0;
    for (const DecisionPath& path : decision_paths(tree)) {
        // A path to nothing (id 0) is an entry without an object.
        const std::optional<ObjectRef> target =
            path.audio_node_id != 0 ? target_of(path.audio_node_id) : std::nullopt;
        if (!target && path.audio_node_id != 0) {
            note(Text::ExportDecisionObjectNotFound, localized(owner));
            continue;
        }
        ProjectObject values("MultiSwitchEntry", "",
                             Guid::from_key(std::format("entry:{}:{}", out.id().text(), index++)));
        XmlElement legacy_entry("Entry");
        XmlElement& elements = modern ? values.section("ObjectLists").add("ObjectList").attr("Name", "EntryPath")
                                      : legacy_entry.add("Path");
        for (std::size_t level = 0; level < path.keys.size(); ++level) {
            const DecisionArgument& argument = tree.arguments[level];
            std::optional<ObjectRef> value;
            if (path.keys[level] != 0) {
                value = sync_ref(argument.group_id, path.keys[level], argument.state);
            }
            const ObjectRef& element = value ? *value : groups[level];
            if (modern) {
                elements.add("Reference").add(object_ref(element));
            } else {
                elements.add(object_ref({element.name, element.id, std::nullopt}, "PathElementRef"));
            }
        }
        // Weight and probability: properties of the entry (MultiSwitchEntry).
        if (path.weight != 50) {
            values.set("Weight", PropType::Int32, path.weight);
        }
        if (path.probability != 100) {
            values.set("Probability", PropType::Int32, path.probability);
        }
        if (modern) {
            if (target) {
                values.reference("AudioNode", *target);
            }
            entries.add("Reference").add("Local").add(values.to_xml());
            continue;
        }
        const XmlElement properties = values.to_xml();
        for (const XmlElement& child : properties.children()) {
            if (child.name() == "PropertyList") {
                legacy_entry.add(child);
            }
        }
        if (target) {
            legacy_entry.add("AudioNodeInfo")
                .add(object_ref({target->name, target->id, std::nullopt}, "AudioNodeRef"))
                .attr("Platform", "Linked");
        }
        entries.add(std::move(legacy_entry));
    }
}

// ------------------------------------------------------------------ transitions

void ProjectBuilder::apply_transitions(std::int64_t id, const NodeView& initial, ProjectObject& out) {
    ProjectObject root = transition_folder(id);
    const std::vector<TransitionRule> rules = read_transition_rules(initial);
    for (std::size_t i = 0; i < rules.size(); ++i) {
        root.add_child(transition_object(id, rules[i], i));
    }
    add_transition_list(std::move(root), out);
}

ProjectObject ProjectBuilder::track_transition(std::int64_t track, const TrackSwitch& switching) {
    ProjectObject out("MusicTransition", "Transition", Guid::ranked(std::format("transition:{}:0", track), 0));
    if (switching.sync_type != 7) {
        set_int16(out, "ExitSourceAt", switching.sync_type);
    }
    if (switching.cue_filter != 0) {
        out.set("ExitSourceCustomCueMatchName", PropType::String, cue_name(switching.cue_filter));
    }
    XmlElement& info = out.section("TransitionInfo");
    add_fade(switching.source_fade, "EnableSourceFadeOut", "SourceFadeOut", kFadeOut, out, info);
    add_fade(switching.destination_fade, "EnableDestinationFadeIn", "DestinationFadeIn", kFadeIn, out, info);
    return out;
}

void ProjectBuilder::apply_track_switch(const TrackSwitch& switching, std::vector<ProjectObject>& sequences,
                                        ProjectObject& out) {
    if (const auto group = group_ref(switching.group_id, switching.state)) {
        out.reference("SwitchGroupOrStateGroup", *group);
    } else {
        note(Text::ExportSwitchTrackGroupNotFound);
        return;
    }
    if (const auto value = sync_ref(switching.group_id, switching.default_value, switching.state)) {
        out.reference("DefaultSwitchOrState", *value);
    }
    for (std::size_t i = 0; i < sequences.size() && i < switching.values.size(); ++i) {
        if (const auto value = sync_ref(switching.group_id, switching.values[i], switching.state)) {
            // After the ClipList (the schema's order), so not a reference of the object.
            sequences[i].section("ReferenceList").add("Reference").attr("Name", "TrackSequenceSwitch").add(object_ref(*value));
        }
    }
}

std::optional<ObjectRef> ProjectBuilder::sync_ref(std::int64_t group, std::int64_t value, bool state) const {
    return state ? state_ref(group, value) : switch_ref(group, value);
}

ProjectObject ProjectBuilder::transition_object(std::int64_t container, const TransitionRule& rule, std::size_t index) {
    const std::string name = index == 0 ? "Transition" : std::format("Transition {}", index);
    ProjectObject out("MusicTransition", name,
                    Guid::ranked(std::format("transition:{}:{}", container, index), static_cast<std::uint16_t>(index)));
    const auto context = [&](const std::vector<std::int64_t>& ids, std::string_view type, std::string_view object) {
        if (ids.empty() || ids.front() == kAnyObject) {
            return;
        }
        if (ids.size() > 1) {
            note(Text::ExportTransitionSeveralObjects);
        }
        if (const auto ref = audio_ref(ids.front())) {
            set_int16(out, std::string(type), 2);
            out.reference(std::string(object), *ref);
        } else {
            set_int16(out, std::string(type), 1);  // nothing
        }
    };
    context(rule.sources, "SourceContextType", "SourceContextObject");
    context(rule.destinations, "DestinationContextType", "DestinationContextObject");

    if (rule.sync_type != 7) {
        set_int16(out, "ExitSourceAt", rule.sync_type);
    }
    if (rule.source_cue_filter != 0) {
        out.set("ExitSourceCustomCueMatchName", PropType::String, cue_name(rule.source_cue_filter));
    }
    if (!rule.play_post_exit) {
        set_flag(out, "PlaySourcePostExit", false);
    }
    if (rule.entry_type != 0) {
        set_int16(out, "DestinationJumpPositionPreset", rule.entry_type);
    }
    if (rule.jump_to_type != 0) {
        set_int16(out, "DestinationPlaylistJumpTo", rule.jump_to_type);
    }
    if (rule.match_source_cue_name) {
        set_int16(out, "JumpToCustomCueMatchMode", 0);
    } else if (rule.destination_cue_filter != 0) {
        out.set("JumpToCustomCueMatchName", PropType::String, cue_name(rule.destination_cue_filter));
    }
    if (!rule.play_pre_entry) {
        set_flag(out, "PlayDestinationPreEntry", false);
    }

    XmlElement& info = out.section("TransitionInfo");
    // The item is in the playlist the rule goes to (a child of a switch container).
    if (rule.jump_to_type == 1 && rule.jump_to_id != 0 && !rule.destinations.empty()) {
        const std::int64_t playlist = rule.destinations.front();
        info.add(object_ref({"", Guid::from_key(std::format("playlist-item:{}:{}", playlist, rule.jump_to_id)),
                             std::nullopt},
                            "JumpToPlaylistItemRef"));
    }
    if (rule.transition) {
        set_flag(out, "UseTransitionObject", true);
        if (const auto ref = audio_ref(rule.transition->segment_id)) {
            info.add(object_ref(*ref, "TransitionObjectRef"));
        }
        if (!rule.transition->play_pre_entry) {
            set_flag(out, "PlayTransitionPreEntry", false);
        }
        if (!rule.transition->play_post_exit) {
            set_flag(out, "PlayTransitionPostExit", false);
        }
    }
    add_fade(rule.source_fade, "EnableSourceFadeOut", "SourceFadeOut", kFadeOut, out, info);
    add_fade(rule.destination_fade, "EnableDestinationFadeIn", "DestinationFadeIn", kFadeIn, out, info);
    if (rule.transition) {
        add_fade(rule.transition->fade_in, "EnableTransitionFadeIn", "TransitionFadeIn", kFadeIn, out, info);
        add_fade(rule.transition->fade_out, "EnableTransitionFadeOut", "TransitionFadeOut", kFadeOut, out, info);
    }
    return out;
}

std::string ProjectBuilder::cue_name(std::int64_t hash) {
    if (const auto it = cue_names_.find(hash); it != cue_names_.end()) {
        return it->second;
    }
    note(Text::ExportCueNameUnknown);
    return "None";
}

}  // namespace wq::project
