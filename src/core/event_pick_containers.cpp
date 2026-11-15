// The Picker in containers: Random/Sequence, Switch and Blend.

#include "core/event_picker.h"

#include "core/bank_view.h"
#include "core/blend.h"
#include "core/rtpc.h"
#include "core/states.h"
#include "core/variants.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <cmath>


namespace wq::pick_detail {

namespace {

std::vector<Item> playlist(const wwiser::Hierarchy& hierarchy, const wwiser::Object& container, bool weighted) {
    std::vector<Item> items;
    for (const NodeView& item : initial_values(container).object("CAkPlayList").list("pItems").items()) {
        const double weight = weighted ? std::max(item.number_or("weight", 50000), 0.0) : 1.0;
        items.push_back({item.integer_or("ulPlayID", 0), weight});
    }
    if (items.empty()) {
        for (const auto* child : hierarchy.children(container)) {
            if (const auto id = wwiser::Hierarchy::id(*child)) {
                items.push_back({*id, 1});
            }
        }
    }
    return items;
}

}  // namespace

void Picker::push(const wwiser::Object& container, PickStep::Way way, std::size_t count, int depth) {
    step_at_[depth] = pick_.steps.size();
    pick_.steps.push_back({&container, way, 0, count, 0, {}, 0, false});
}

// Tries the children from `index` on, round the list; the step of this
// container gets the index of the one that plays.
std::optional<double> Picker::try_from(const wwiser::Object& container, const std::vector<std::int64_t>& children,
std::size_t index, int depth, double at) {
    for (std::size_t i = 0; i < children.size(); ++i) {
        const std::size_t position = (index + i) % children.size();
        const auto* child = hierarchy_.object(children[position], container);
        if (const auto end = child ? walk(*child, depth + 1, at) : std::nullopt) {
            pick_.steps[mine(depth)].index = position;
            return end;
        }
    }
    return std::nullopt;
}

std::optional<double> Picker::random_or_sequence(const wwiser::Object& container, int depth, double at) {
    const NodeView initial = initial_values(container);
    const NodeView bits(initial.field("byBitVector"));
    const auto items = playlist(hierarchy_, container, bits.integer_or("_bIsUsingWeight", 1) != 0);
    std::vector<std::int64_t> ids;
    for (const Item& item : items) {
        ids.push_back(item.id);
    }
    const bool sequence = initial.integer_or("eMode", 0) == 1;
    const bool shuffle = initial.integer_or("eRandomMode", 0) == 1;
    const bool continuous = bits.integer_or("bIsContinuous", 0) != 0;
    const auto way = continuous ? PickStep::Way::Continuous
                     : sequence ? PickStep::Way::Sequence
                     : shuffle  ? PickStep::Way::Shuffle
                                : PickStep::Way::Random;
    push(container, way, items.size(), depth);
    std::optional<double> end;
    if (!items.empty()) {
        end = continuous ? play_continuous(container, initial, items, ids, sequence, shuffle, depth, at)
                         : try_from(container, ids, choose(container, initial, items, sequence, shuffle), depth, at);
    }
    if (!end) {
        pop(depth);
    }
    return end;
}

std::size_t Picker::choose(const wwiser::Object& container, const NodeView& initial, const std::vector<Item>& items,
bool sequence, bool shuffle) {
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    if (sequence) {
        auto& next = memory_.next[id];
        const std::size_t index = next % items.size();
        next = index + 1;
        return index;
    }
    return random_index(id, items, shuffle, static_cast<std::size_t>(initial.integer_or("wAvoidRepeatCount", 1)));
}

// The children one after another, round after round (sLoopCount), with
// the transition between them.
std::optional<double> Picker::play_continuous(const wwiser::Object& container, const NodeView& initial,
const std::vector<Item>& items, const std::vector<std::int64_t>& ids,
bool sequence, bool shuffle, int depth, double at) {
    const auto loops = initial.integer_or("sLoopCount", 1);
    const int rounds = loops <= 0 ? kInfiniteRounds : static_cast<int>(std::min<std::int64_t>(loops, 16));
    const auto mode = initial.integer_or("eTransitionMode", 0);
    const double transition = std::max(initial.number_or("fTransitionTime", 0), 0.0) / 1000.0;
    const bool crossfade = mode == kCrossfadeAmp || mode == kCrossfadePower;
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    memory_.next[id] = 0;  // a continuous sequence starts from the top each play

    std::optional<double> end;
    double time = at;
    double round_start = at;
    std::size_t played = 0;
    std::optional<std::size_t> previous;  // first voice of the previous child
    for (int round = 0; round < rounds; ++round) {
        round_start = time;
        for (std::size_t k = 0; k < items.size(); ++k) {
            if (time - at > kMaxSeconds || pick_.voices.size() >= kMaxVoices) {
                break;
            }
            const std::size_t index = sequence ? k : choose(container, initial, items, false, shuffle);
            const auto* child = hierarchy_.object(ids[index], container);
            const std::size_t from = pick_.voices.size();
            const auto child_end = child ? walk(*child, depth + 1, time) : std::nullopt;
            if (!child_end) {
                continue;
            }
            ++played;
            if (crossfade && previous) {
                fade_in(from, transition);
                for (std::size_t i = *previous; i < from; ++i) {
                    pick_.voices[i].fade_out = std::max(pick_.voices[i].fade_out, transition);
                    pick_.voices[i].end = std::min(pick_.voices[i].stop(), time + transition);
                }
            }
            previous = from;
            end = later(end, child_end);
            const double length = *child_end - time;
            time = mode == kDelay       ? *child_end + transition
                   : crossfade          ? time + std::max(length - transition, 0.01)
                   : mode == kTriggerRate ? time + (transition > 0 ? transition : length)
                                        : *child_end;
        }
    }
    pick_.steps[mine(depth)].index = played;
    if (loops <= 0 && end && time > round_start) {
        continuous_loop_ = LoopRegion{round_start, time};  // the last round, to where the next one would start
    }
    return end;
}

// Weighted among the ones not played lately (shuffle: not this round).
std::size_t Picker::random_index(std::int64_t container, const std::vector<Item>& items, bool shuffle, std::size_t avoid) {
    auto& recent = memory_.recent[container];
    auto& played = memory_.played[container];
    avoid = std::min(avoid, items.size() - 1);
    while (recent.size() > avoid) {
        recent.pop_front();
    }
    if (played.size() >= items.size()) {
        played.clear();
    }
    const auto excluded = [&](std::int64_t id) {
        return std::ranges::find(recent, id) != recent.end() || (shuffle && played.contains(id));
    };
    std::vector<double> weights;
    for (const Item& item : items) {
        weights.push_back(excluded(item.id) ? 0.0 : item.weight);
    }
    if (std::ranges::all_of(weights, [](double w) { return w <= 0.0; })) {
        weights.assign(items.size(), 1.0);
    }
    std::discrete_distribution<std::size_t> pick(weights.begin(), weights.end());
    const std::size_t index = pick(memory_.random);
    if (avoid > 0) {
        recent.push_back(items[index].id);
        if (recent.size() > avoid) {
            recent.pop_front();
        }
    }
    played.insert(items[index].id);
    return index;
}

// All children of the switch value play together: the value of its group,
// or its default one.
std::optional<double> Picker::switch_container(const wwiser::Object& container, int depth, double at) {
    const NodeView initial = initial_values(container);
    const auto groups = switch_groups(container);
    const bool state = initial.integer_or("eGroupType", 0) == kStateGroup;
    const auto group_id = initial.integer_or("ulGroupID", 0);
    std::vector<GroupUse::Value> values;
    for (const SwitchGroup& value : groups) {
        values.push_back(
            {value.id, value.nodes.empty() ? nullptr : hierarchy_.object(value.nodes.front(), container)});
    }
    const std::int64_t value =
        use_group(state, group_id, values).value_or(initial.integer_or("ulDefaultSwitch", 0));
    push(container, PickStep::Way::Switch, groups.size(), depth);
    std::size_t group = groups.size();  // none
    {
        PickStep& step = pick_.steps.back();
        step.value = value;
        step.group = group_id;
        step.state = state;
        for (std::size_t i = 0; i < groups.size(); ++i) {
            step.values.push_back(groups[i].field);
            if (groups[i].id == value) {
                group = i;
            }
        }
        step.index = group;
    }
    std::optional<double> end;
    if (group < groups.size()) {
        for (const auto node : groups[group].nodes) {
            const auto* child = hierarchy_.object(node, container);
            end = later(end, child ? walk(*child, depth + 1, at) : std::nullopt);
        }
    }
    if (end) {
        return end;
    }
    // Nothing plays for this value: keep the way here, to choose another.
    if (unplayable_steps_.empty()) {
        unplayable_steps_ = pick_.steps;
    }
    pop(depth);
    return std::nullopt;
}

// Blend layers and the tracks of a music segment: all at once.
std::optional<double> Picker::together(const wwiser::Object& parent, PickStep::Way way, int depth, double at) {
    const auto ids = child_ids(hierarchy_, parent);
    const auto tracks = way == PickStep::Way::Blend ? read_blend_tracks(initial_values(parent))
                                                    : std::vector<BlendTrack>{};
    push(parent, way, ids.size(), depth);
    std::optional<double> end;
    std::size_t playing = 0;
    for (const auto child : ids) {
        const auto* object = hierarchy_.object(child, parent);
        const std::size_t from = pick_.voices.size();
        if (const auto child_end = object ? walk(*object, depth + 1, at) : std::nullopt) {
            end = later(end, child_end);
            ++playing;
            crossfade(tracks, child, from);
        }
    }
    if (!end) {
        pop(depth);
        return std::nullopt;
    }
    pick_.steps[mine(depth)].index = playing;
    return end;
}

// A Blend layer by the game parameters of its tracks: the volume of the
// child (0..1) on the crossfade curve.
void Picker::crossfade(const std::vector<BlendTrack>& tracks, std::int64_t child, std::size_t from) {
    for (const BlendTrack& track : tracks) {
        if (track.control_id == 0 || track.source != RtpcSource::GameParameter) {
            continue;
        }
        const auto found = std::ranges::find(track.children, child, &BlendChild::child_id);
        if (found == track.children.end() || found->crossfade.points.empty()) {
            continue;
        }
        const double gain = curve_value(found->crossfade, use_parameter(track.control_id, found->crossfade));
        const double db = gain > 1e-10 ? std::max(kSilenceDb, 20.0 * std::log10(gain)) : kSilenceDb;
        for (std::size_t i = from; i < pick_.voices.size(); ++i) {
            pick_.voices[i].volume_db += db;
        }
    }
}

}  // namespace wq::pick_detail
