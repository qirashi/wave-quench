// The Picker in music playlists: groups and segments with their loops, the
// transition rules between segments, an endless item laid as rounds.

#include "core/event_picker.h"

#include "core/music.h"
#include "core/music_sync.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <limits>
#include <utility>

namespace wq::pick_detail {

namespace {

std::size_t segment_count(const PlaylistItem& item) {
    std::size_t count = item.segment_id != 0 ? 1 : 0;
    for (const PlaylistItem& child : item.children) {
        count += segment_count(child);
    }
    return count;
}

bool find_playlist_item(const PlaylistItem& item, std::int64_t id, std::vector<const PlaylistItem*>& path) {
    if (item.id == id) {
        return true;
    }
    for (const PlaylistItem& child : item.children) {
        if (find_playlist_item(child, id, path)) {
            path.push_back(&child);
            return true;
        }
    }
    return false;
}

}  // namespace

// A music playlist from its root group; the step counts the segments laid.
std::optional<double> Picker::music_playlist(const wwiser::Object& container, const PlaylistItem& root, int depth,
                                             double at) {
    push(container, PickStep::Way::Playlist, segment_count(root), depth);
    PlaylistRun run{at};
    if (entry_ && entry_->playlist_item != 0) {
        find_playlist_item(root, std::exchange(entry_->playlist_item, 0), run.jump_path);
    }
    play_playlist_item(container, root, depth, run);
    if (!run.end) {
        pop(depth);
        return std::nullopt;
    }
    pick_.steps[mine(depth)].index = run.played;
    return run.end;
}

// An item as many times as it loops (with the random part of the count);
// one that loops forever ends the playlist.
void Picker::play_playlist_item(const wwiser::Object& container, const PlaylistItem& item, int depth,
                                PlaylistRun& run) {
    if (run.stopped) {
        return;
    }
    const int loops = loop_count(item);
    if (loops == 0) {
        play_endless(container, item, depth, run);
        return;
    }
    for (int i = 0; i < loops && !run.stopped; ++i) {
        play_playlist_once(container, item, depth, run);
    }
}

void Picker::play_playlist_once(const wwiser::Object& container, const PlaylistItem& item, int depth,
                                PlaylistRun& run) {
    if (item.segment_id != 0) {
        play_playlist_segment(container, item, depth, run);
        return;
    }
    const PlaylistItem* first = nullptr;
    if (!run.jump_path.empty()) {
        first = run.jump_path.back();
        run.jump_path.pop_back();
    }
    for (const PlaylistItem* child : playlist_children(item, first)) {
        play_playlist_item(container, *child, depth, run);
    }
}

// 0: forever.
int Picker::loop_count(const PlaylistItem& item) {
    return loop_count(item.loop, item.loop_min, item.loop_max);
}

int Picker::loop_count(std::int64_t base, std::int64_t min, std::int64_t max) {
    if (base <= 0) {
        return 0;
    }
    const auto low = std::min(min, max);
    const auto high = std::max(min, max);
    const auto offset = low == high ? low : std::uniform_int_distribution<std::int64_t>(low, high)(memory_.random);
    return static_cast<int>(std::clamp<std::int64_t>(base + offset, 1, std::numeric_limits<int>::max()));
}

// An item that loops forever, in rounds: the second one repeats until the
// sound is stopped and the third leads into it again (its pre-entry), more
// while a change of the game is still to come. Nothing plays after it.
void Picker::play_endless(const wwiser::Object& container, const PlaylistItem& item, int depth, PlaylistRun& run) {
    std::vector<double> round_entries;
    for (int round = 0; !run.stopped; ++round) {
        const std::size_t first = segments_.size();
        play_playlist_once(container, item, depth, run);
        const auto laid = std::find_if(segments_.begin() + static_cast<std::ptrdiff_t>(first), segments_.end(),
                                       [](const SegmentPlay& play) { return !play.stinger; });
        if (laid == segments_.end()) {
            break;  // nothing of it is laid
        }
        round_entries.push_back(laid->entry());
        if (round + 1 >= kMusicRounds && round_entries.back() > last_change()) {
            break;
        }
    }
    if (round_entries.size() >= 2) {
        continuous_loop_ = LoopRegion{round_entries[round_entries.size() - 2], round_entries.back()};
    }
    run.stopped = true;
}

// A segment of the playlist: the first one from the start of the playlist,
// the next ones on the exit cue of the one before by the transition rule
// between them.
void Picker::play_playlist_segment(const wwiser::Object& container, const PlaylistItem& item, int depth,
                                   PlaylistRun& run) {
    const auto* segment = hierarchy_.object(item.segment_id, container);
    if (!segment) {
        return;
    }
    if (pick_.voices.size() >= kMaxVoices) {
        run.stopped = true;
        return;
    }
    const std::size_t index = segments_.size();
    std::optional<double> end;
    if (!run.previous) {
        end = walk(*segment, depth + 1, run.start);
    } else {
        const SegmentPlay from = segments_[*run.previous];
        if (from.exit() > kMaxPlaylistSeconds) {
            run.stopped = true;
            return;
        }
        const TransitionRule rule = rule_for(container, from.segment, segment);
        const double time = from.exit();
        leave({time, from.first_voice, from.end_voice, rule.play_post_exit, rule.source_fade});
        end = enter(container, rule, time, time - from.entry(), segment, depth);
    }
    run.end = later(run.end, end);
    for (std::size_t i = segments_.size(); i-- > index;) {
        if (segments_[i].segment == segment && !segments_[i].stinger) {
            segments_[i].playlist = &container;
            segments_[i].playlist_item = item.id;
            run.previous = i;
            ++run.played;
            break;
        }
    }
}

// The items of a group that play once through it: all of a continuous
// sequence in their order, as many as it has of a continuous random one
// (each once with shuffle), one of a step group (the next one, or one by
// weight).
std::vector<const PlaylistItem*> Picker::playlist_children(const PlaylistItem& group, const PlaylistItem* first) {
    std::vector<const PlaylistItem*> out;
    if (group.children.empty()) {
        return out;
    }
    if (group.mode == PlaylistMode::StepSequence) {
        auto& next = memory_.next[group.id];
        const std::size_t index =
            first ? static_cast<std::size_t>(first - group.children.data()) : next % group.children.size();
        next = index + 1;
        out.push_back(&group.children[index]);
        return out;
    }
    if (group.mode == PlaylistMode::StepRandom || group.mode == PlaylistMode::ContinuousRandom) {
        std::vector<Item> items;
        for (const PlaylistItem& child : group.children) {
            items.push_back({child.id, group.using_weight ? child.weight : 1.0});
        }
        const auto avoid = static_cast<std::size_t>(std::max<std::int64_t>(group.avoid_repeat, 0));
        const std::size_t count = group.mode == PlaylistMode::StepRandom ? 1 : group.children.size();
        if (first) {
            out.push_back(first);
            memory_.played[group.id] = {first->id};
            memory_.recent[group.id] = {first->id};
        }
        while (out.size() < count) {
            out.push_back(&group.children[random_index(group.id, items, group.shuffle, avoid)]);
        }
        return out;
    }
    for (const PlaylistItem& child :
         std::span(group.children).subspan(first ? static_cast<std::size_t>(first - group.children.data()) : 0)) {
        out.push_back(&child);
    }
    return out;
}

// When the last change of the game values comes, in seconds; 0 without one.
double Picker::last_change() const {
    double last = 0;
    for (const GameChange& change : history_) {
        last = std::max(last, change.at);
    }
    return last;
}

}  // namespace wq::pick_detail
