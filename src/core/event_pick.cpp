#include "core/event_pick.h"

#include "core/bank_view.h"
#include "core/blend.h"
#include "core/music.h"
#include "core/rtpc.h"
#include "core/states.h"
#include "core/variants.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>

namespace wwtools {
namespace {

constexpr int kMaxDepth = 40;            // a broken bank may loop
constexpr double kMaxSeconds = 60;       // continuous containers stop here
constexpr std::size_t kMaxVoices = 64;
constexpr int kInfiniteRounds = 2;       // rounds of an endless continuous container: the 2nd repeats
constexpr double kMaxLoopEnd = 170;      // seconds; the mix stops at 180
constexpr double kTimeTolerance = 1e-3;  // of a play: the .wem and the bank differ in the last ms
constexpr double kUnknownLength = 1.0;   // seconds, a .wem without a length in its header
constexpr double kSilenceDb = -200;

// AkGroupType of a Switch container.
constexpr std::int64_t kStateGroup = 1;
// AkValueMeaning of SetGameParameter.
constexpr std::int64_t kValueDefault = 0;
constexpr std::int64_t kValueOffset = 2;

// AkTransitionMode of a continuous Random/Sequence.
constexpr std::int64_t kCrossfadeAmp = 1;
constexpr std::int64_t kCrossfadePower = 2;
constexpr std::int64_t kDelay = 3;
constexpr std::int64_t kTriggerRate = 5;

struct Item {
    std::int64_t id = 0;
    double weight = 1;
};

// The values of an object (the first object of it: "...InitialValues").
NodeView initial_values(const wwiser::Object& object) {
    const std::vector<NodeView> objects = NodeView(&object).items();
    return objects.empty() ? NodeView() : objects.front();
}

NodeView node_base(const wwiser::Object& object) {
    const NodeView initial = initial_values(object);
    const NodeView music = music_node_params(initial);
    return (music ? music : initial).object("NodeBaseParams");
}

// Delay of an action without its random part: the order the actions run in.
double action_delay(const wwiser::Object& action) {
    for (const BankProp& prop : bank_props(initial_values(action))) {
        if (prop.name == "DelayTime") {
            return union_int(prop.bits) / 1000.0;
        }
    }
    return 0;
}

std::vector<const wwiser::Object*> in_time_order(std::vector<const wwiser::Object*> actions) {
    std::ranges::stable_sort(actions, {}, [](const wwiser::Object* action) { return action_delay(*action); });
    return actions;
}

bool volume_param(std::string_view name) {
    return name == "Volume" || name == "MakeUpGain";
}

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

std::vector<std::int64_t> child_ids(const wwiser::Hierarchy& hierarchy, const wwiser::Object& parent) {
    std::vector<std::int64_t> ids;
    for (const auto* child : hierarchy.children(parent)) {
        if (const auto id = wwiser::Hierarchy::id(*child)) {
            ids.push_back(*id);
        }
    }
    return ids;
}

class Picker {
public:
    Picker(const wwiser::Hierarchy& hierarchy, const GameValues& game, const MediaLength& media_length,
           PickMemory& memory)
        : hierarchy_(hierarchy), game_(game), media_length_(media_length), memory_(memory) {}

    Pick run(const wwiser::Object& start) {
        if (!walk(start, 0, 0.0)) {
            pick_.steps = std::move(unplayable_steps_);
        }
        close_loop();
        for (GroupUse& group : pick_.groups) {
            group.set_by_event = (group.state ? pick_.set.states : pick_.set.switches).contains(group.id);
        }
        for (ParameterUse& parameter : pick_.parameters) {
            parameter.set_by_event = pick_.set.parameters.contains(parameter.id);
        }
        return std::move(pick_);
    }

private:
    // Adds what the object plays from `at`; the time it ends, or nothing.
    std::optional<double> walk(const wwiser::Object& object, int depth, double at) {
        if (depth > kMaxDepth || pick_.voices.size() >= kMaxVoices) {
            return std::nullopt;
        }
        const auto kind = object.name();
        if (kind == "CAkEvent") {
            std::optional<double> end;
            for (const auto* action : in_time_order(hierarchy_.actions(object))) {
                end = later(end, run_action(*action, depth, at));
            }
            return end;
        }
        if (kind.starts_with("CAkAction")) {
            return run_action(object, depth, at);
        }
        if (kind == "CAkRanSeqCntr") {
            return random_or_sequence(object, depth, at);
        }
        if (kind == "CAkSwitchCntr") {
            return switch_container(object, depth, at);
        }
        if (kind == "CAkLayerCntr") {
            return together(object, PickStep::Way::Blend, depth, at);
        }
        if (kind == "CAkMusicSegment") {
            return together(object, PickStep::Way::Together, depth, at);
        }
        if (kind == "CAkMusicTrack") {
            return music_track(object, depth, at);
        }
        if (const auto end = own_source(object, at)) {
            return end;
        }
        for (const auto child : child_ids(hierarchy_, object)) {
            const auto* found = hierarchy_.object(child, object);
            if (const auto end = found ? walk(*found, depth + 1, at) : std::nullopt) {
                return end;
            }
        }
        return std::nullopt;
    }

    static std::optional<double> later(std::optional<double> a, std::optional<double> b) {
        if (!a) {
            return b;
        }
        return b ? std::max(*a, *b) : a;
    }

    double uniform(double min, double max) {
        if (max <= min) {
            return min;
        }
        return std::uniform_real_distribution<double>(min, max)(memory_.random);
    }

    std::optional<double> run_action(const wwiser::Object& action, int depth, double at) {
        if (set_value(action)) {
            return std::nullopt;
        }
        if (action.name() != "CAkActionPlay") {
            ++pick_.skipped_actions;
            return std::nullopt;
        }
        return action_play(action, depth, at);
    }

    // SetSwitch, SetState, SetGameParameter: the value for what plays after it.
    bool set_value(const wwiser::Object& action) {
        const auto kind = action.name();
        const NodeView initial = initial_values(action);
        if (kind == "CAkActionSetSwitch") {
            const NodeView params = initial.object("SwitchActionParams");
            const auto group = params.integer_or("ulSwitchGroupID", 0);
            pick_.set.switches[group] = game_.switches[group] = params.integer_or("ulSwitchStateID", 0);
            return true;
        }
        if (kind == "CAkActionSetState") {
            const NodeView params = initial.object("StateActionParams");
            const auto group = params.integer_or("ulStateGroupID", 0);
            pick_.set.states[group] = game_.states[group] = params.integer_or("ulTargetStateID", 0);
            return true;
        }
        if (kind == "CAkActionSetGameParameter") {
            const NodeView params = initial.object("ValueActionParams").object("GameParameterActionSpecificParams");
            const NodeView range = params.object("RANGED_PARAMETER<float>");
            const auto id = initial.integer_or("idExt", initial.integer_or("ulTargetID", 0));
            const double amount =
                range.number_or("base", 0) + uniform(range.number_or("min", 0), range.number_or("max", 0));
            const auto meaning = params.integer_or("eValueMeaning", 1);
            const double value = meaning == kValueOffset    ? parameter(id) + amount
                                 : meaning == kValueDefault ? default_parameter(id)
                                                            : amount;
            pick_.set.parameters[id] = game_.parameters[id] = value;
            return true;
        }
        if (kind == "CAkActionSetRTPC") {
            const NodeView params = initial.object("RTPCActionParams");
            const auto id = params.integer_or("RTPC_ID", 0);
            pick_.set.parameters[id] = game_.parameters[id] = params.number_or("fRTPCValue", 0);
            return true;
        }
        return false;
    }

    double default_parameter(std::int64_t id) const {
        const auto found = game_.parameter_defaults.find(id);
        return found != game_.parameter_defaults.end() ? found->second : 0.0;
    }

    double parameter(std::int64_t id) const {
        const auto found = game_.parameters.find(id);
        return found != game_.parameters.end() ? found->second : default_parameter(id);
    }

    // The value of the parameter for the curve; the parameter goes to the
    // list, its range grows to the ends of the curve.
    double use_parameter(std::int64_t id, const Curve& curve) {
        auto found = std::ranges::find(pick_.parameters, id, &ParameterUse::id);
        if (found == pick_.parameters.end()) {
            const double value = parameter(id);
            pick_.parameters.push_back({id, value, value, value, false});
            found = std::prev(pick_.parameters.end());
            if (!curve.points.empty()) {
                found->min = curve.points.front().x;
                found->max = curve.points.back().x;
            }
        }
        if (!curve.points.empty()) {
            found->min = std::min(found->min, curve.points.front().x);
            found->max = std::max(found->max, curve.points.back().x);
        }
        found->value = parameter(id);  // the event may have set it since
        return found->value;
    }

    std::optional<std::int64_t> group_value(bool state, std::int64_t id) const {
        const auto& values = state ? game_.states : game_.switches;
        const auto found = values.find(id);
        return found != values.end() ? std::optional(found->second) : std::nullopt;
    }

    // The group goes to the list with these values; its value now.
    std::optional<std::int64_t> use_group(bool state, std::int64_t id, const std::vector<GroupUse::Value>& values) {
        auto found = std::ranges::find_if(pick_.groups,
                                          [&](const GroupUse& group) { return group.state == state && group.id == id; });
        if (found == pick_.groups.end()) {
            pick_.groups.push_back({state, id, group_value(state, id), false, {}});
            found = std::prev(pick_.groups.end());
        }
        for (const GroupUse::Value& value : values) {
            if (std::ranges::find(found->values, value.id, &GroupUse::Value::id) == found->values.end()) {
                found->values.push_back(value);
            }
        }
        found->value = group_value(state, id);  // the event may have set it since
        return found->value;
    }

    // A Play action: its delay (with the Randomizer), probability and fade-in.
    std::optional<double> action_play(const wwiser::Object& action, int depth, double at) {
        const NodeView initial = initial_values(action);
        double delay = 0;
        double fade = 0;
        double probability = 100;
        for (const BankProp& prop : bank_props(initial)) {
            if (prop.name == "DelayTime") {
                delay = union_int(prop.bits) / 1000.0;
            } else if (prop.name == "TransitionTime") {
                fade = union_int(prop.bits) / 1000.0;
            } else if (prop.name == "Probability") {
                probability = prop.value;
            }
        }
        for (const BankRange& range : bank_ranges(initial)) {
            if (range.name == "DelayTime") {
                delay += uniform(union_int(range.min_bits), union_int(range.max_bits)) / 1000.0;
            } else if (range.name == "TransitionTime") {
                fade += uniform(union_int(range.min_bits), union_int(range.max_bits)) / 1000.0;
            }
        }
        if (probability < 100 && uniform(0, 100) >= probability) {
            return std::nullopt;
        }
        const auto* target = hierarchy_.target(action);
        const std::size_t from = pick_.voices.size();
        const auto end = target ? walk(*target, depth + 1, at + std::max(delay, 0.0)) : std::nullopt;
        fade_in(from, fade);
        return end;
    }

    void fade_in(std::size_t from, double seconds) {
        for (std::size_t i = from; i < pick_.voices.size(); ++i) {
            pick_.voices[i].fade_in = std::max(pick_.voices[i].fade_in, seconds);
        }
    }

    // A sound (or a music track) playing its first loaded source.
    std::optional<double> own_source(const wwiser::Object& object, double at) {
        for (const auto& source : wwiser::Hierarchy::sources(object)) {
            const auto seconds = media_length_(source.source_id);
            if (!seconds) {
                continue;
            }
            Voice voice;
            voice.sound = &object;
            voice.media = source;
            voice.start = at;
            apply_props(object, voice);
            const double rate = std::exp2(voice.pitch_cents / 1200.0);
            voice.length = (*seconds > 0 ? *seconds : kUnknownLength) / rate;
            pick_.voices.push_back(voice);
            return pick_.voices.back().stop();
        }
        return std::nullopt;
    }

    // Volume and pitch of the sound and its parents (with their game
    // parameters and states), loops and initial delay.
    void apply_props(const wwiser::Object& sound, Voice& voice) {
        int levels = 0;
        for (const wwiser::Object* object = &sound; object && levels < kMaxDepth;
             object = hierarchy_.parent(*object), ++levels) {
            const NodeView base = node_base(*object);
            apply_rtpcs(base.object("InitialRTPC"), voice);
            apply_states(base.object("StateChunk"), voice);
            const NodeView params = base.object("NodeInitialParams");
            for (const BankProp& prop : bank_props(params)) {
                if (prop.name == "Volume" || prop.name == "MakeUpGain") {
                    voice.volume_db += prop.value;
                } else if (prop.name == "Pitch") {
                    voice.pitch_cents += prop.value;
                } else if (prop.name == "InitialDelay") {
                    voice.start += std::max(prop.value, 0.0);
                } else if (prop.name == "Loop" && object == &sound) {
                    voice.infinite = prop.value == 0;  // close_loop sets its plays
                    voice.plays = std::max(1, static_cast<int>(prop.value));
                }
            }
            for (const BankRange& range : bank_ranges(params)) {
                if (range.name == "Volume" || range.name == "MakeUpGain") {
                    voice.volume_db += uniform(range.min, range.max);
                } else if (range.name == "Pitch") {
                    voice.pitch_cents += uniform(range.min, range.max);
                }
            }
        }
    }

    void apply_rtpcs(const NodeView& initial_rtpc, Voice& voice) {
        for (const Rtpc& rtpc : read_rtpcs(initial_rtpc)) {
            if (rtpc.source != RtpcSource::GameParameter) {
                continue;
            }
            const double x = use_parameter(rtpc.control_id, rtpc.curve);
            if (volume_param(rtpc.param)) {
                voice.volume_db += curve_value(rtpc.curve, x);
            } else if (rtpc.param == "Pitch") {
                voice.pitch_cents += curve_value(rtpc.curve, x);
            }
        }
    }

    // Each state group goes to the list; the values of the state set now are added.
    void apply_states(const NodeView& chunk, Voice& voice) {
        if (!chunk) {
            return;
        }
        for (const StateGroupUse& group : read_state_chunk(chunk).groups) {
            std::vector<GroupUse::Value> values;
            for (const StateAssignment& state : group.states) {
                values.push_back({state.state_id, nullptr});
            }
            const auto value = use_group(true, group.group_id, values);
            const auto state = std::ranges::find(group.states, value.value_or(0), &StateAssignment::state_id);
            const auto* object = state != group.states.end() ? hierarchy_.object(state->values_id) : nullptr;
            if (!object) {
                continue;
            }
            for (const StateValue& prop : read_state_values(NodeView(object))) {
                if (volume_param(prop.param)) {
                    voice.volume_db += prop.value;
                } else if (prop.param == "Pitch") {
                    voice.pitch_cents += prop.value;
                }
            }
        }
    }

    std::size_t mine(int depth) const { return step_at_.at(depth); }

    void push(const wwiser::Object& container, PickStep::Way way, std::size_t count, int depth) {
        step_at_[depth] = pick_.steps.size();
        pick_.steps.push_back({&container, way, 0, count, 0, {}, 0, false});
    }

    void pop(int depth) { pick_.steps.resize(mine(depth)); }

    // Tries the children from `index` on, round the list; the step of this
    // container gets the index of the one that plays.
    std::optional<double> try_from(const wwiser::Object& container, const std::vector<std::int64_t>& children,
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

    std::optional<double> random_or_sequence(const wwiser::Object& container, int depth, double at) {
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

    std::size_t choose(const wwiser::Object& container, const NodeView& initial, const std::vector<Item>& items,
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
    std::optional<double> play_continuous(const wwiser::Object& container, const NodeView& initial,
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
    std::size_t random_index(std::int64_t container, const std::vector<Item>& items, bool shuffle, std::size_t avoid) {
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
    std::optional<double> switch_container(const wwiser::Object& container, int depth, double at) {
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
    std::optional<double> together(const wwiser::Object& parent, PickStep::Way way, int depth, double at) {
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
    void crossfade(const std::vector<BlendTrack>& tracks, std::int64_t child, std::size_t from) {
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

    // A music track: the clips of its sub-track at their places in the
    // segment. A random or sequence track plays one sub-track, maybe an empty
    // one; a switch track the sub-track of the value of its group.
    std::optional<double> music_track(const wwiser::Object& track, int depth, double at) {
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
    std::optional<std::size_t> choose_sub_track(const wwiser::Object& track, const NodeView& initial,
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
    std::optional<std::size_t> switch_sub_track(const wwiser::Object& track, const NodeView& initial,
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
    std::optional<double> music_clip(const wwiser::Object& track, const MusicClip& clip, double at) {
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

    // An endless loop is heard once after everything else has ended, and then
    // repeats: the last play of the longest looping sound, or else the last
    // round of an endless continuous container.
    void close_loop() {
        const Voice* longest = nullptr;
        double others_end = 0;  // where the sounds that end have ended and all loops have started
        for (const Voice& voice : pick_.voices) {
            if (!voice.infinite || voice.length <= 0) {
                others_end = std::max(others_end, voice.stop());
                continue;
            }
            others_end = std::max(others_end, voice.start);
            if (!longest || voice.length > longest->length) {
                longest = &voice;
            }
        }
        if (!longest) {
            pick_.loop = continuous_loop_;
            return;
        }
        const double length = longest->length;
        const double after = std::max(others_end - longest->start, 0.0);
        auto plays = 1 + static_cast<int>(std::ceil(after / length - kTimeTolerance));
        plays = std::min(plays, std::max(1, static_cast<int>((kMaxLoopEnd - longest->start) / length)));
        const double end = longest->start + plays * length;
        pick_.loop = LoopRegion{end - length, end};
        for (Voice& voice : pick_.voices) {
            if (voice.infinite && voice.length > 0) {
                voice.plays = std::max(1, static_cast<int>(std::ceil((end - voice.start) / voice.length - kTimeTolerance)));
                voice.end = std::min(voice.end.value_or(end), end);
            }
        }
    }

    const wwiser::Hierarchy& hierarchy_;
    GameValues game_;
    const MediaLength& media_length_;
    PickMemory& memory_;
    Pick pick_;
    std::vector<PickStep> unplayable_steps_;
    std::unordered_map<int, std::size_t> step_at_;
    std::optional<LoopRegion> continuous_loop_;
};

}  // namespace

std::unordered_map<std::int64_t, double> parameter_defaults(std::span<const wwiser::Root* const> banks) {
    std::unordered_map<std::int64_t, double> defaults;
    for (const wwiser::Root* bank : banks) {
        for (const NodeView& item : NodeView(bank).object("GlobalSettingsChunk").list("pRTPCMgr").items()) {
            defaults.try_emplace(item.integer_or("RTPC_ID", 0), item.number_or("fValue", 0));
        }
    }
    return defaults;
}

Pick pick_sound(const wwiser::Hierarchy& hierarchy, const wwiser::Object& start, const GameValues& game,
                const MediaLength& media_length, PickMemory& memory) {
    return Picker(hierarchy, game, media_length, memory).run(start);
}

}  // namespace wwtools
