#include "core/music.h"

#include <wwiser/fnv.h>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <variant>

namespace wq {
namespace {

constexpr double kWeightScale = 1000;  // the bank keeps playlist weights * 1000

Curve automation_curve(const NodeView& item, ClipAutomationType type) {
    // Volume automation is stored like a dB curve; the others as they are.
    Curve curve;
    curve.scaling = type == ClipAutomationType::Volume ? CurveScaling::DB : CurveScaling::None;
    for (const NodeView& point : item.list("pArrayGraphPoints").items()) {
        curve.points.push_back({point.number_or("From", 0), curve_y(point.number_or("To", 0), curve.scaling),
                                static_cast<CurveShape>(point.integer_or("Interp", 4))});
    }
    return curve;
}

MusicFade read_fade(const NodeView& fade) {
    return {fade.integer_or("transitionTime", 0), static_cast<CurveShape>(fade.integer_or("eFadeCurve", 4)),
            fade.integer_or("iFadeOffset", 0)};
}

PlaylistItem read_playlist_item(const NodeView& item) {
    PlaylistItem out;
    out.id = item.integer_or("playlistItemID", 0);
    out.segment_id = item.integer_or("SegmentID", 0);
    out.mode = static_cast<PlaylistMode>(item.integer_or("eRSType", -1));
    out.loop = item.integer_or("Loop", 1);
    out.loop_min = item.integer_or("LoopMin", 0);
    out.loop_max = item.integer_or("LoopMax", 0);
    out.weight = static_cast<double>(item.integer_or("Weight", 50000)) / kWeightScale;
    out.avoid_repeat = item.integer_or("wAvoidRepeatCount", 0);
    out.using_weight = item.integer_or("bIsUsingWeight", 0) != 0;
    out.shuffle = item.integer_or("bIsShuffle", 0) != 0;
    for (const NodeView& child : item.list("pPlayList").items()) {
        out.children.push_back(read_playlist_item(child));
    }
    return out;
}

TrackSwitch read_track_switch(const NodeView& initial) {
    TrackSwitch out;
    const NodeView params = initial.object("SwitchParams");
    out.state = params.integer_or("eGroupType", 0) == 1;
    out.group_id = params.integer_or("uGroupID", 0);
    out.default_value = params.integer_or("uDefaultSwitch", 0);
    for (const NodeView& item : params.list("arSwitchAssoc").items()) {
        out.values.push_back(item.integer_or("ulSwitchAssoc", 0));
    }
    const NodeView trans = initial.object("TransParams");
    out.source_fade = read_fade(trans.object("srcFadeParams"));
    out.sync_type = trans.integer_or("eSyncType", 0);
    out.cue_filter = trans.integer_or("uCueFilterHash", 0);
    out.destination_fade = read_fade(trans.object("destFadeParams"));
    return out;
}

TransitionRule read_rule(const NodeView& item) {
    TransitionRule rule;
    rule.sources = item.integers("srcID");
    rule.destinations = item.integers("dstID");

    const NodeView source = item.object("AkMusicTransSrcRule");
    rule.source_fade = read_fade(source);
    rule.sync_type = source.integer_or("eSyncType", 0);
    rule.source_cue_filter = source.integer_or("uCueFilterHash", 0);
    rule.play_post_exit = source.integer_or("bPlayPostExit", 0) != 0;

    const NodeView destination = item.object("AkMusicTransDstRule");
    rule.destination_fade = read_fade(destination);
    rule.destination_cue_filter = destination.integer_or("uCueFilterHash", 0);
    rule.jump_to_id = destination.integer_or("uJumpToID", 0);
    rule.jump_to_type = destination.integer_or("eJumpToType", 0);
    rule.entry_type = destination.integer_or("eEntryType", 0);
    rule.play_pre_entry = destination.integer_or("bPlayPreEntry", 0) != 0;
    rule.match_source_cue_name = destination.integer_or("bDestMatchSourceCueName", 0) != 0;

    if (const NodeView object = item.object("AkMusicTransitionObject")) {
        rule.transition = TransitionSegment{object.integer_or("segmentID", 0), read_fade(object.object("fadeInParams")),
                                            read_fade(object.object("fadeOutParams")),
                                            object.integer_or("bPlayPreEntry", 0) != 0,
                                            object.integer_or("bPlayPostExit", 0) != 0};
    }
    return rule;
}

}  // namespace

NodeView music_node_params(const NodeView& initial) {
    const NodeView trans = initial.object("MusicTransNodeParams");
    return (trans ? trans : initial).object("MusicNodeParams");
}

NodeView node_base(const wwiser::Object& object) {
    const NodeView initial = initial_values(object);
    const NodeView music = music_node_params(initial);
    return (music ? music : initial).object("NodeBaseParams");
}

MusicMeter read_music_meter(const NodeView& music_node_params) {
    const NodeView meter = music_node_params.object("AkMeterInfo");
    return {meter.number_or("fGridPeriod", 0),
            meter.number_or("fGridOffset", 0),
            meter.number_or("fTempo", 120),
            meter.integer_or("uTimeSigNumBeatsBar", 4),
            meter.integer_or("uTimeSigBeatValue", 4),
            music_node_params.integer_or("bMeterInfoFlag", 0) != 0,
            music_node_params ? music_node_params.node()->root().version() : 0u};
}

std::vector<MusicStinger> read_music_stingers(const NodeView& music_node_params) {
    std::vector<MusicStinger> stingers;
    for (const NodeView& item : music_node_params.list("pStingers").items()) {
        stingers.push_back({item.integer_or("TriggerID", 0), item.integer_or("SegmentID", 0),
                            item.integer_or("SyncPlayAt", 0), item.integer_or("uCueFilterHash", 0),
                            item.integer_or("DontRepeatTime", 0), item.integer_or("numSegmentLookAhead", 0)});
    }
    return stingers;
}

MusicTrackInfo read_music_track(const NodeView& initial) {
    MusicTrackInfo track;
    track.type = static_cast<MusicTrackType>(initial.integer_or("eTrackType", 0));
    track.sub_tracks = static_cast<std::size_t>(initial.integer_or("numSubTrack", 0));
    track.look_ahead_ms = initial.integer_or("iLookAheadTime", 100);
    for (const NodeView& item : initial.list("pPlaylist").items()) {
        track.clips.push_back({static_cast<std::size_t>(item.integer_or("trackID", 0)),
                               item.integer_or("sourceID", 0),
                               item.integer_or("eventID", 0),
                               item.number_or("fPlayAt", 0),
                               item.number_or("fBeginTrimOffset", 0),
                               item.number_or("fEndTrimOffset", 0),
                               item.number_or("fSrcDuration", 0)});
    }
    for (const NodeView& item : initial.list("pItems").items()) {
        const auto type = static_cast<ClipAutomationType>(item.integer_or("eAutoType", 0));
        track.automation.push_back(
            {static_cast<std::size_t>(item.integer_or("uClipIndex", 0)), type, automation_curve(item, type)});
    }
    if (track.type == MusicTrackType::Switch) {
        track.switching = read_track_switch(initial);
    }
    return track;
}

MusicSegmentInfo read_music_segment(const NodeView& initial) {
    MusicSegmentInfo segment;
    segment.duration_ms = initial.number_or("fDuration", 0);
    for (const NodeView& item : initial.list("pArrayMarkers").items()) {
        std::string name;
        if (const wwiser::Field* field = item.field("pMarkerName")) {
            if (auto value = field->value(); auto* text = std::get_if<std::string>(&value)) {
                name = std::move(*text);
            }
        }
        segment.cues.push_back({item.integer_or("id", 0), item.number_or("fPosition", 0), std::move(name)});
    }
    return segment;
}

std::uint32_t entry_cue_id() {
    return wwiser::fnv::hash("Entry Cue");
}

std::uint32_t exit_cue_id() {
    return wwiser::fnv::hash("Exit Cue");
}

double entry_cue_ms(const MusicSegmentInfo& segment) {
    const auto found = std::ranges::find(segment.cues, std::int64_t{entry_cue_id()}, &MusicCue::id);
    return found != segment.cues.end() ? found->position_ms : 0;
}

double exit_cue_ms(const MusicSegmentInfo& segment) {
    const auto found = std::ranges::find(segment.cues, std::int64_t{exit_cue_id()}, &MusicCue::id);
    return found != segment.cues.end() ? found->position_ms : segment.duration_ms;
}

std::optional<ClipFade> clip_fade(const ClipAutomation& automation, double clip_seconds) {
    const std::vector<CurvePoint>& points = automation.curve.points;
    if (points.size() < 2) {
        return std::nullopt;
    }
    if (automation.type == ClipAutomationType::FadeIn) {
        return ClipFade{points.back().x - points.front().x, points.front().shape};
    }
    const CurvePoint& start = points[points.size() - 2];
    return ClipFade{clip_seconds - start.x, start.shape};
}

std::optional<PlaylistItem> read_music_playlist(const NodeView& initial) {
    const std::vector<NodeView> items = initial.list("pPlayList").items();
    if (items.empty()) {
        return std::nullopt;
    }
    return read_playlist_item(items.front());
}

std::vector<TransitionRule> read_transition_rules(const NodeView& initial) {
    std::vector<TransitionRule> rules;
    for (const NodeView& item : initial.object("MusicTransNodeParams").list("pRules").items()) {
        rules.push_back(read_rule(item));
    }
    return rules;
}

}  // namespace wq
