#include "core/music_length.h"

#include "core/bank_view.h"
#include "core/media.h"
#include "core/music.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <unordered_map>

namespace wwtools {
namespace {

constexpr double kSameEndMs = 1.0;      // a segment ends with its clips
constexpr double kSameLengthMs = 0.001;  // a clip already of the new length

// "CAkMusicTrack" -> its "MusicTrackInitialValues".
NodeView initial_values(const wwiser::Object& object) {
    const std::vector<NodeView> items = NodeView(&object).items();
    return items.empty() ? NodeView() : items.front();
}

// One AkTrackSrcInfo, with the values it will have.
struct Clip {
    NodeView item;
    double play_at = 0;
    double begin_trim = 0;
    double end_trim = 0;
    double duration = 0;
    bool edited = false;

    double end() const noexcept { return play_at + duration + end_trim; }
};

Clip read_clip(const NodeView& item) {
    return {item, item.number_or("fPlayAt", 0), item.number_or("fBeginTrimOffset", 0),
            item.number_or("fEndTrimOffset", 0), item.number_or("fSrcDuration", 0)};
}

// The source is `duration_ms` long now; trims that no longer fit are dropped.
void fit_clip(Clip& clip, double duration_ms) {
    clip.duration = duration_ms;
    if (clip.begin_trim >= duration_ms) {
        clip.begin_trim = 0;
    }
    if (clip.end_trim < 0 && duration_ms + clip.end_trim <= clip.begin_trim) {
        clip.end_trim = 0;
    }
    clip.edited = true;
}

void add_edit(std::vector<FieldEdit>& edits, const NodeView& node, std::string_view name, double value) {
    const wwiser::Field* field = node.field(name);
    const auto old = field ? field_number(*field) : std::nullopt;
    if (old && *old != value) {
        edits.push_back({field, value});
    }
}

void add_clip_edits(std::vector<FieldEdit>& edits, const Clip& clip) {
    add_edit(edits, clip.item, "fSrcDuration", clip.duration);
    add_edit(edits, clip.item, "fBeginTrimOffset", clip.begin_trim);
    add_edit(edits, clip.item, "fEndTrimOffset", clip.end_trim);
}

// The clips of a track; those of `id` fitted to the new length.
std::vector<Clip> track_clips(const NodeView& initial, std::int64_t id, double duration_ms) {
    std::vector<Clip> clips;
    for (const NodeView& item : initial.list("pPlaylist").items()) {
        Clip clip = read_clip(item);
        if (item.integer_or("sourceID", 0) == id && std::abs(clip.duration - duration_ms) > kSameLengthMs) {
            fit_clip(clip, duration_ms);
        }
        clips.push_back(clip);
    }
    return clips;
}

// Where the last clip of the segment's tracks ends, before and after.
struct SegmentEnd {
    double before = -std::numeric_limits<double>::infinity();
    double after = -std::numeric_limits<double>::infinity();
};

void add_segment_edits(std::vector<FieldEdit>& edits, const NodeView& initial, const SegmentEnd& end) {
    const auto duration = initial.number("fDuration");
    if (!duration || !std::isfinite(end.before) || std::abs(end.before - *duration) >= kSameEndMs ||
        std::abs(end.after - end.before) <= kSameLengthMs) {
        return;
    }
    add_edit(edits, initial, "fDuration", end.after);
    for (const NodeView& marker : initial.list("pArrayMarkers").items()) {
        const double position = marker.number_or("fPosition", 0);
        if (std::abs(position - *duration) < kSameEndMs || position > end.after) {
            add_edit(edits, marker, "fPosition", end.after);
        }
    }
}

// The music tracks of one bank by id.
std::unordered_map<std::int64_t, const wwiser::Object*> bank_tracks(const wwiser::Root& bank) {
    std::unordered_map<std::int64_t, const wwiser::Object*> tracks;
    for (const auto* item : hirc_items(bank)) {
        if (item->name() == "CAkMusicTrack") {
            if (const auto track_id = wwiser::Hierarchy::id(*item)) {
                tracks.emplace(*track_id, item);
            }
        }
    }
    return tracks;
}

bool plays(const NodeView& track, std::int64_t id) {
    const auto items = track.list("pPlaylist").items();
    return std::ranges::any_of(items, [id](const NodeView& item) { return item.integer_or("sourceID", 0) == id; });
}

void add_bank_edits(std::vector<FieldEdit>& edits, const wwiser::Root& bank, std::int64_t id, double duration_ms) {
    const auto tracks = bank_tracks(bank);
    for (const auto& [track_id, track] : tracks) {
        for (const Clip& clip : track_clips(initial_values(*track), id, duration_ms)) {
            if (clip.edited) {
                add_clip_edits(edits, clip);
            }
        }
    }
    for (const auto* item : hirc_items(bank)) {
        if (item->name() != "CAkMusicSegment") {
            continue;
        }
        const NodeView initial = initial_values(*item);
        SegmentEnd end;
        bool touched = false;
        for (const auto child : music_node_params(initial).object("Children").integers("ulChildID")) {
            const auto track = tracks.find(child);
            if (track == tracks.end()) {
                continue;
            }
            const NodeView track_initial = initial_values(*track->second);
            touched = touched || plays(track_initial, id);
            for (const Clip& clip : track_clips(track_initial, id, duration_ms)) {
                end.before = std::max(end.before, read_clip(clip.item).end());
                end.after = std::max(end.after, clip.end());
            }
        }
        if (touched) {
            add_segment_edits(edits, initial, end);
        }
    }
}

}  // namespace

std::vector<FieldEdit> music_length_edits(std::span<const wwiser::Root* const> banks, std::int64_t id,
                                          double duration_ms) {
    std::vector<FieldEdit> edits;
    for (const auto* bank : banks) {
        add_bank_edits(edits, *bank, id, duration_ms);
    }
    return edits;
}

}  // namespace wwtools
