#include "core/event_pick.h"

#include "core/event_picker.h"

#include "core/bank_view.h"
#include "core/decision_tree.h"
#include "core/effects.h"
#include "core/music.h"
#include "core/music_sync.h"
#include "core/rtpc.h"
#include "core/states.h"

#include <wwiser/hierarchy.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>


namespace wq::pick_detail {

std::vector<std::int64_t> child_ids(const wwiser::Hierarchy& hierarchy, const wwiser::Object& parent) {
    std::vector<std::int64_t> ids;
    for (const auto* child : hierarchy.children(parent)) {
        if (const auto id = wwiser::Hierarchy::id(*child)) {
            ids.push_back(*id);
        }
    }
    return ids;
}

namespace {

bool volume_param(std::string_view name) {
    return name == "Volume" || name == "MakeUpGain";
}

bool bus_volume_param(std::string_view name) {
    return name == "BusVolume" || volume_param(name);
}

bool pitch_param(std::string_view name) {
    return name == "Pitch";
}

bool lowpass_param(std::string_view name) {
    return name == "LPF" || name == "OutputBusLPF";
}

bool highpass_param(std::string_view name) {
    return name == "HPF" || name == "OutputBusHPF";
}

bool has_voice_filters(std::uint32_t bank_version) {
    return bank_version >= 135;
}

bool maximum_filter(const GameValues& game, std::uint32_t version) {
    // STMG first carries uFilterBehavior after v140.
    return version > 140 && game.maximum_filter_accumulation.value_or(false);
}

void accumulate_filter(double& amount, double contribution, bool maximum) {
    amount = maximum ? std::max(amount, contribution) : amount + contribution;
}

constexpr double kMinRamp = 0.005;  // seconds: a parameter step without a click

// The curve goes to `db` at `at` over `ramp` seconds; a step before the
// last one has ended starts from where that one has got to.
void add_ramp(Curve& curve, double at, double db, double ramp) {
    if (curve.points.empty()) {
        curve.points.push_back({at, db, CurveShape::Linear});
        return;
    }
    const double now = curve_value(curve, at);
    std::erase_if(curve.points, [at](const CurvePoint& point) { return point.x > at; });
    curve.points.push_back({at, now, CurveShape::Linear});
    curve.points.push_back({at + std::max(ramp, kMinRamp), db, CurveShape::Linear});
}

}  // namespace

Pick Picker::run(const wwiser::Object& start) {
    if (!walk(start, 0, 0.0)) {
        pick_.steps = std::move(unplayable_steps_);
    }
    for (const GameChange& change : history_) {
        if (change.trigger != 0) {
            post_trigger(change.trigger, change.at, 1);
        }
    }
    apply_state_changes();
    drop_silent_voices();
    close_loop();
    for (GroupUse& group : pick_.groups) {
        group.set_by_event = (group.state ? pick_.set.states : pick_.set.switches).contains(group.id);
    }
    for (ParameterUse& parameter : pick_.parameters) {
        parameter.set_by_event = pick_.set.parameters.contains(parameter.id);
    }
    return std::move(pick_);
}

// Adds what the object plays from `at`; the time it ends, or nothing.
std::optional<double> Picker::walk(const wwiser::Object& object, int depth, double at) {
    if (depth > kMaxDepth || pick_.voices.size() >= kMaxVoices) {
        return std::nullopt;
    }
    const auto kind = object.name();
    if (kind == "CAkEvent") {
        std::optional<double> end;
        for (const ScheduledAction& action : schedule_actions(object, at)) {
            end = later(end, run_action(*action.action, depth, action.at));
        }
        return end;
    }
    if (kind.starts_with("CAkAction")) {
        return run_action(object, depth, at + sample_action_delay(object));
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
        return music_segment(object, depth, at);
    }
    if (kind == "CAkMusicTrack") {
        return music_track(object, depth, at);
    }
    if (kind == "CAkMusicRanSeqCntr") {
        const auto playlist = read_music_playlist(initial_values(object));
        if (const auto end = playlist ? music_playlist(object, *playlist, depth, at) : std::nullopt) {
            return end;
        }
    }
    if (kind == "CAkMusicSwitchCntr" && !read_decision_tree(initial_values(object)).arguments.empty()) {
        return music_switch(object, depth, at);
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

std::optional<double> Picker::later(std::optional<double> a, std::optional<double> b) {
    if (!a) {
        return b;
    }
    return b ? std::max(*a, *b) : a;
}

double Picker::uniform(double min, double max) {
    if (max <= min) {
        return min;
    }
    return std::uniform_real_distribution<double>(min, max)(memory_.random);
}

std::optional<double> Picker::run_action(const wwiser::Object& action, int depth, double at) {
    if (set_value(action, at)) {
        return std::nullopt;
    }
    if (action.name() == "CAkActionTrigger") {
        const NodeView initial = initial_values(action);
        post_trigger(initial.integer_or("idExt", initial.integer_or("ulTargetID", 0)), at, depth);
        return std::nullopt;
    }
    if (action.name() == "CAkActionStop" || action.name() == "CAkActionPause" || action.name() == "CAkActionResume" ||
        action.name() == "CAkActionSeek") {
        control_action(action, at);
        return std::nullopt;
    }
    if (action.name() != "CAkActionPlay") {
        ++pick_.skipped_actions;
        return std::nullopt;
    }
    return action_play(action, depth, at);
}

double Picker::sample_action_delay(const wwiser::Object& action) {
    const NodeView initial = initial_values(action);
    if (action.root().version() <= 56) {
        return std::max(0.0, (initial.number_or("tDelay", 0) +
                              uniform(initial.number_or("tDelayMin", 0), initial.number_or("tDelayMax", 0))) /
                                 1000.0);
    }
    double delay = 0;
    for (const BankProp& prop : bank_props(initial)) {
        if (prop.name == "DelayTime") {
            delay = union_int(prop.bits);
        }
    }
    for (const BankRange& range : bank_ranges(initial)) {
        if (range.name == "DelayTime") {
            delay += uniform(union_int(range.min_bits), union_int(range.max_bits));
        }
    }
    return std::max(0.0, delay / 1000.0);
}

std::vector<ScheduledAction> Picker::schedule_actions(const wwiser::Object& event, double at) {
    std::vector<ScheduledAction> actions;
    for (const wwiser::Object* action : hierarchy_.actions(event)) {
        actions.push_back({action, at + sample_action_delay(*action)});
    }
    // Sample once before sorting. Equal-time actions keep their order in the bank.
    std::ranges::stable_sort(actions, {}, &ScheduledAction::at);
    return actions;
}

bool Picker::action_targets_voice(const wwiser::Object& action, const Voice& voice) const {
    const NodeView initial = initial_values(action);
    const auto type = NodeView(&action).integer_or("ulActionType", 0);
    // Legacy banks store the same scope in bits 4–6 instead of bits 1–3.
    const bool legacy = action.root().version() <= 56;
    const auto scope = legacy ? (type & 0x70) >> 3 : type & 0xFE;
    const bool except = scope == 8;
    const bool all = scope == 4 || except;
    const auto* target = hierarchy_.target(action);
    if (!all && !target) {
        return false;
    }
    bool matches = all;
    if (target && wwiser::Hierarchy::is_bus(*target) && voice.sound) {
        const auto buses = output_buses(*voice.sound);
        matches = matches || std::ranges::find(buses, target) != buses.end();
    }
    for (const wwiser::Object* node = voice.sound; node && !matches; node = hierarchy_.parent(*node)) {
        matches = node == target;
    }
    // For global "all except" actions, the listed objects and their descendants are excluded.
    if (except) {
        const NodeView exceptions = action.name() == "CAkActionSeek"
                                        ? initial.object("SeekActionParams").object("ExceptParams")
                                        : initial.object("ActiveActionParams").object("ExceptParams");
        for (const NodeView& exception : exceptions.list("listElementException").items()) {
            const auto id = exception.integer_or("ulID", 0);
            if ((legacy || exception.integer_or("bIsBus", 0) != 0) && voice.sound) {
                const auto buses = output_buses(*voice.sound);
                if (std::ranges::any_of(
                        buses, [id](const wwiser::Object* bus) { return wwiser::Hierarchy::id(*bus) == id; })) {
                    return false;
                }
            }
            for (const wwiser::Object* node = voice.sound; node; node = hierarchy_.parent(*node)) {
                if (wwiser::Hierarchy::id(*node) == id) {
                    return false;
                }
            }
        }
    }
    return matches;
}

double Picker::seek_position(const Voice& voice, double requested, bool nearest_marker) const {
    if (!nearest_marker) {
        return requested;
    }
    const auto media = media_length_(voice.media.source_id);
    if (!media || media->markers.empty()) {
        return requested;
    }
    const double rate = std::exp2(voice.pitch_cents / 1200.0);
    const auto nearest = std::ranges::min_element(
        media->markers, {}, [rate, requested](double marker) { return std::abs(marker / rate - requested); });
    return *nearest / rate;
}

void Picker::control_action(const wwiser::Object& action, double at) {
    const auto kind = action.name();
    const NodeView initial = initial_values(action);
    const bool stopping = kind == "CAkActionStop";
    const bool pausing = kind == "CAkActionPause";
    const bool resuming = kind == "CAkActionResume";
    const bool seeking = kind == "CAkActionSeek";
    const NodeView active = initial.object("ActiveActionParams");
    double fade = 0;
    for (const BankProp& prop : bank_props(initial)) {
        if (prop.name == "TransitionTime") {
            fade = union_int(prop.bits) / 1000.0;
        }
    }
    for (const BankRange& range : bank_ranges(initial)) {
        if (range.name == "TransitionTime") {
            fade += uniform(union_int(range.min_bits), union_int(range.max_bits)) / 1000.0;
        }
    }
    if (action.root().version() <= 56) {
        fade =
            (active.number_or("TTime", 0) + uniform(active.number_or("TTimeMin", 0), active.number_or("TTimeMax", 0))) /
            1000.0;
    }
    fade = std::max(0.0, fade);
    const auto shape = static_cast<CurveShape>(NodeView(active.field("byBitVector")).integer_or("eFadeCurve", 4));

    const NodeView seek_params = initial.object("SeekActionParams");
    const NodeView seek_range = seek_params.object("RandomizerModifier");
    const double seek_value =
        seeking
            ? std::max(0.0, seek_range.number_or("fSeekValue", 0) + uniform(seek_range.number_or("fSeekValueMin", 0),
                                                                            seek_range.number_or("fSeekValueMax", 0)))
            : 0;
    const bool seek_relative = seek_params.integer_or("bIsSeekRelativeToDuration", 0) != 0;
    const bool seek_marker = seek_params.integer_or("bSnapToNearestMarker", 0) != 0;

    if (stopping) {
        std::erase_if(paused_, [&](const PausedVoice& item) { return action_targets_voice(action, item.voice); });
    }
    if (resuming) {
        std::vector<PausedVoice> remaining;
        for (const PausedVoice& pause : paused_) {
            if (!action_targets_voice(action, pause.voice)) {
                remaining.push_back(pause);
                continue;
            }
            Voice voice = pause.voice;
            // Resume at the paused source offset; the silence between actions is excluded.
            voice.start = std::max(at, pause.paused_at);
            voice.fade_in = fade;
            voice.fade_in_shape = shape;
            if (voice.end) {
                voice.end = voice.start + std::max(*voice.end - pause.paused_at, 0.0);
            }
            if (pick_.voices.size() < kMaxVoices) {
                pick_.voices.push_back(std::move(voice));
            }
        }
        paused_ = std::move(remaining);
        return;
    }
    if (seeking) {
        for (PausedVoice& pause : paused_) {
            if (action_targets_voice(action, pause.voice) && pause.voice.length > 0) {
                const double position =
                    seek_relative ? std::clamp(seek_value, 0.0, 1.0) * pause.voice.length : seek_value / 1000.0;
                pause.voice.offset = seek_position(pause.voice, position, seek_marker);
                if (!pause.voice.infinite) {
                    pause.voice.end =
                        pause.paused_at + std::max(0.0, pause.voice.heard(pause.voice.plays) - pause.voice.offset);
                }
            }
        }
    }
    const std::size_t count = pick_.voices.size();
    for (std::size_t i = 0; i < count; ++i) {
        Voice& voice = pick_.voices[i];
        if (!action_targets_voice(action, voice) || (!voice.infinite && voice.stop() <= at) || voice.start > at) {
            continue;
        }
        if (stopping || pausing) {
            const double pause_at = at + fade;
            if (pausing && paused_.size() < kMaxVoices) {
                Voice continuation = voice;
                const double played =
                    std::max(0.0, std::min(pause_at, voice.infinite ? pause_at : voice.stop()) - voice.start);
                continuation.offset += played;
                if (continuation.source_loop && continuation.source_loop->end > continuation.source_loop->start &&
                    continuation.offset >= continuation.source_loop->end) {
                    const LoopRegion loop = *continuation.source_loop;
                    continuation.offset =
                        loop.start + std::fmod(continuation.offset - loop.start, loop.end - loop.start);
                } else if (!continuation.source_loop && continuation.length > 0 && continuation.infinite) {
                    continuation.offset = std::fmod(continuation.offset, continuation.length);
                }
                if (!continuation.infinite) {
                    continuation.end = pause_at + std::max(0.0, voice.stop() - pause_at);
                }
                continuation.fade_in = 0;
                continuation.fade_out = 0;
                paused_.push_back({std::move(continuation), pause_at});
            }
            if (voice.infinite && voice.length > 0) {
                voice.infinite = false;
                voice.plays = std::max(1, plays_to(voice, pause_at - voice.start + voice.offset + voice.period()));
            }
            fade_voice_out(voice, at, fade, shape);
        } else if (seeking && voice.length > 0) {
            Voice continuation = voice;
            const double requested =
                seek_relative ? std::clamp(seek_value, 0.0, 1.0) * voice.length : seek_value / 1000.0;
            const double position = seek_position(voice, requested, seek_marker);
            continuation.start = at;
            continuation.offset = position;
            continuation.fade_in = 0;
            continuation.fade_out = 0;
            if (!continuation.infinite) {
                continuation.end = at + std::max(0.0, continuation.heard(continuation.plays) - position);
            }
            if (voice.infinite) {
                voice.infinite = false;
                voice.plays = std::max(1, plays_to(voice, at - voice.start + voice.offset + voice.period()));
            }
            end_voice_at(voice, at);
            if (pick_.voices.size() < kMaxVoices) {
                pick_.voices.push_back(std::move(continuation));
            }
        }
    }
}

// SetSwitch, SetState, SetGameParameter: the value for what plays after it.
bool Picker::set_value(const wwiser::Object& action, double at) {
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
        const auto before = group_value(true, group);
        const auto after = params.integer_or("ulTargetStateID", 0);
        update_playing_state(group, at, before, after);
        pick_.set.states[group] = game_.states[group] = after;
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
        update_playing_parameter(id, at, parameter(id), value);
        pick_.set.parameters[id] = game_.parameters[id] = value;
        return true;
    }
    if (kind == "CAkActionSetRTPC") {
        const NodeView params = initial.object("RTPCActionParams");
        const auto id = params.integer_or("RTPC_ID", 0);
        const double value = params.number_or("fRTPCValue", 0);
        update_playing_parameter(id, at, parameter(id), value);
        pick_.set.parameters[id] = game_.parameters[id] = value;
        return true;
    }
    return false;
}

void Picker::update_playing_state(std::int64_t group, double at, std::optional<std::int64_t> before,
                                  std::optional<std::int64_t> after) {
    if (before == after) {
        return;
    }
    initial_event_states_.try_emplace(group, before);
    event_state_changes_[group].push_back({at, before, after});
}

void Picker::apply_parameter_change(Voice& voice, std::int64_t id, double at, double before, double after) {
    if (!voice.sound || (!voice.infinite && voice.stop() <= at)) {
        return;
    }
    auto step = [&](Curve& curve, double delta) {
        if (curve.points.empty()) {
            curve.points.push_back({voice.start, 0, CurveShape::Linear});
        }
        if (at <= voice.start) {
            // A scheduled voice starts with the new value and keeps its automation.
            for (CurvePoint& point : curve.points) {
                point.y += delta;
            }
            return;
        }
        add_ramp(curve, at, curve_value(curve, at) + delta, 0);
    };
    auto apply = [&](const NodeView& base, bool bus) {
        const auto rtpcs = read_rtpcs(base.object("InitialRTPC"));
        for (const Rtpc& rtpc : rtpcs) {
            if (rtpc.control_id != id || rtpc.source != RtpcSource::GameParameter) {
                continue;
            }
            const double delta = rtpc_curve_value(rtpc.curve, after) - rtpc_curve_value(rtpc.curve, before);
            if (!std::isfinite(delta) || delta == 0) {
                continue;
            }
            if (bus ? bus_volume_param(rtpc.param) : volume_param(rtpc.param)) {
                step(voice.volume, delta);
            } else if (!bus && pitch_param(rtpc.param)) {
                step(voice.pitch, delta);
            } else if (lowpass_param(rtpc.param)) {
                step(voice.filters.lowpass.states, delta);
            } else if (highpass_param(rtpc.param)) {
                step(voice.filters.highpass.states, delta);
            }
        }
    };
    for (const wwiser::Object* node = voice.sound; node; node = hierarchy_.parent(*node)) {
        apply(node_base(*node), false);
    }
    for (const wwiser::Object* bus : output_buses(*voice.sound)) {
        apply(initial_values(*bus), true);
    }
}

void Picker::update_playing_parameter(std::int64_t id, double at, double before, double after) {
    if (before == after) {
        return;
    }
    for (Voice& voice : pick_.voices) {
        apply_parameter_change(voice, id, at, before, after);
    }
    for (PausedVoice& voice : paused_) {
        // Paused voices resume with the new game parameter value.
        apply_parameter_change(voice.voice, id, voice.paused_at, before, after);
    }
}

double Picker::default_parameter(std::int64_t id) const {
    const auto found = game_.parameter_defaults.find(id);
    return found != game_.parameter_defaults.end() ? found->second : 0.0;
}

double Picker::parameter(std::int64_t id) const {
    const auto found = game_.parameters.find(id);
    return found != game_.parameters.end() ? found->second : default_parameter(id);
}

// The value of the parameter for the curve; the parameter goes to the
// list, its range grows to the ends of the curve.
double Picker::use_parameter(std::int64_t id, const Curve& curve) {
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

// The value of the group in `values`; a switch group on a game parameter
// the game hasn't set takes the switch of the parameter's value.
std::optional<std::int64_t> Picker::value_in(const GameValues& values, bool state, std::int64_t id) const {
    const auto& set = state ? values.states : values.switches;
    if (const auto found = set.find(id); found != set.end()) {
        return found->second;
    }
    const auto driven = state ? game_.parameter_switches.end() : game_.parameter_switches.find(id);
    if (driven == game_.parameter_switches.end() || driven->second.points.empty()) {
        return std::nullopt;
    }
    const auto control = driven->second.control_id;
    const auto given = values.parameters.find(control);
    const double x = given != values.parameters.end() ? given->second : default_parameter(control);
    std::int64_t value = driven->second.points.front().switch_id;
    for (const SwitchPoint& point : driven->second.points) {
        if (point.x <= x) {
            value = point.switch_id;
        }
    }
    return value != 0 ? std::optional(value) : std::nullopt;
}

std::optional<std::int64_t> Picker::group_value(bool state, std::int64_t id) const {
    return value_in(game_, state, id);
}

// The value the group has when the history starts: what the event set, or
// the first values of the history.
std::optional<std::int64_t> Picker::start_value(bool state, std::int64_t id) const {
    if (state) {
        if (const auto found = initial_event_states_.find(id); found != initial_event_states_.end()) {
            return found->second;
        }
    }
    const auto& set = state ? pick_.set.states : pick_.set.switches;
    if (const auto found = set.find(id); found != set.end()) {
        return found->second;
    }
    return history_.empty() ? group_value(state, id) : value_in(history_.front().values, state, id);
}

// The value of the group at `time` of the mix; without a history, its value now.
std::optional<std::int64_t> Picker::group_value_at(bool state, std::int64_t id, double time) const {
    if (!follows_changes() && (!state || !event_state_changes_.contains(id))) {
        return group_value(state, id);
    }
    auto value = start_value(state, id);
    for (const GroupChange& change : group_changes(state, id, -1.0)) {
        if (change.at <= time) {
            value = change.to;
        }
    }
    return value;
}

// The changes of the group's value after `after`, in time order. A group
// the event sets keeps its value.
std::vector<GroupChange> Picker::group_changes(bool state, std::int64_t id, double after) const {
    std::vector<GroupChange> changes;
    if (!history_.empty() && !(state ? pick_.set.states : pick_.set.switches).contains(id)) {
        auto value = start_value(state, id);
        for (const GameChange& change : history_.subspan(1)) {
            if (change.trigger != 0) {
                continue;
            }
            const auto next = value_in(change.values, state, id);
            if (next != value && change.at > after) {
                changes.push_back({change.at, value, next});
            }
            value = next;
        }
    }
    if (state) {
        if (const auto found = event_state_changes_.find(id); found != event_state_changes_.end()) {
            for (const GroupChange& change : found->second) {
                if (change.at > after) {
                    changes.push_back(change);
                }
            }
        }
    }
    std::ranges::stable_sort(changes, {}, &GroupChange::at);
    return changes;
}

// The group goes to the list with these values; its value now. A switch
// group on a game parameter brings the parameter to the list too.
std::optional<std::int64_t> Picker::use_group(bool state, std::int64_t id, const std::vector<GroupUse::Value>& values) {
    if (const auto driven = game_.parameter_switches.find(id); !state && driven != game_.parameter_switches.end()) {
        Curve range;
        for (const SwitchPoint& point : driven->second.points) {
            range.points.push_back({point.x, 0.0, CurveShape::Constant});
        }
        use_parameter(driven->second.control_id, range);
    }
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

// A Play action: its probability and fade-in. The scheduler already sampled its delay.
std::optional<double> Picker::action_play(const wwiser::Object& action, int depth, double at) {
    const NodeView initial = initial_values(action);
    const NodeView params = initial.object("PlayActionParams");
    double fade = 0;
    double probability = 100;
    for (const BankProp& prop : bank_props(initial)) {
        if (prop.name == "TransitionTime") {
            fade = union_int(prop.bits) / 1000.0;
        } else if (prop.name == "Probability") {
            probability = prop.value;
        }
    }
    for (const BankRange& range : bank_ranges(initial)) {
        if (range.name == "TransitionTime") {
            fade += uniform(union_int(range.min_bits), union_int(range.max_bits)) / 1000.0;
        }
    }
    if (action.root().version() <= 56) {
        fade = (params.number_or("TTime", 0) +
                uniform(params.number_or("TTimeMin", 0), params.number_or("TTimeMax", 0))) / 1000.0;
    }
    if (probability < 100 && uniform(0, 100) >= probability) {
        return std::nullopt;
    }
    const auto* target = hierarchy_.target(action);
    const std::size_t from = pick_.voices.size();
    const auto end = target ? walk(*target, depth + 1, at) : std::nullopt;
    fade_in(from, std::max(fade, 0.0),
            static_cast<CurveShape>(NodeView(params.field("byBitVector")).integer_or("eFadeCurve", 4)));
    return end;
}

void Picker::fade_in(std::size_t from, double seconds, CurveShape shape) {
    for (std::size_t i = from; i < pick_.voices.size(); ++i) {
        Voice& voice = pick_.voices[i];
        if (seconds > voice.fade_in) {
            voice.fade_in = seconds;
            voice.fade_in_shape = shape;
        }
    }
}

// A sound (or a music track) playing its first loaded source.
std::optional<double> Picker::own_source(const wwiser::Object& object, double at) {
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
        voice.length = (seconds->seconds > 0 ? seconds->seconds : kUnknownLength) / rate;
        voice.wem_loop = object.name() == "CAkSound";
        if (voice.wem_loop && seconds->loop && seconds->loop->end <= seconds->seconds) {
            voice.source_loop = LoopRegion{seconds->loop->start / rate, seconds->loop->end / rate};
        }
        pick_.voices.push_back(voice);
        return pick_.voices.back().stop();
    }
    return std::nullopt;
}

// Volume and pitch of the sound and its parents (with their game
// parameters and states), loops and initial delay.
void Picker::apply_props(const wwiser::Object& sound, Voice& voice) {
    int levels = 0;
    const wwiser::Object* child = nullptr;
    for (const wwiser::Object* object = &sound; object && levels < kMaxDepth;
         child = object, object = hierarchy_.parent(*object), ++levels) {
        const auto version = object->root().version();
        const bool voice_filters = has_voice_filters(version);
        const bool maximum = maximum_filter(game_, version);
        const NodeView base = node_base(*object);
        apply_rtpcs(read_rtpcs(base.object("InitialRTPC")), voice, version);
        if (voice_filters && child && object->name() == "CAkLayerCntr") {
            if (const auto child_id = wwiser::Hierarchy::id(*child)) {
                for (const BlendTrack& track : read_blend_tracks(initial_values(*object))) {
                    if (std::ranges::find(track.children, *child_id, &BlendChild::child_id) != track.children.end()) {
                        apply_rtpcs(track.rtpcs, voice, version);
                    }
                }
            }
        }
        apply_states(base.object("StateChunk"), voice);
        const NodeView params = base.object("NodeInitialParams");
        if (version <= 56) {
            voice.volume_db += params.number_or("Volume", 0) +
                               uniform(params.number_or("Volume.min", 0), params.number_or("Volume.max", 0));
            voice.pitch_cents += params.number_or("Pitch", 0) +
                                 uniform(params.number_or("Pitch.min", 0), params.number_or("Pitch.max", 0));
            voice.filters.lowpass.amount += params.number_or("LPF", 0);
            if (object == &sound) {
                const NodeView initial = initial_values(sound);
                const auto loops = loop_count(initial.integer_or("Loop", 1), initial.integer_or("LoopMod.min", 0),
                                              initial.integer_or("LoopMod.max", 0));
                voice.infinite = loops == 0;
                voice.plays = std::max(1, loops);
            }
        }
        for (const BankProp& prop : bank_props(params)) {
            if (prop.name == "Volume" || prop.name == "MakeUpGain") {
                voice.volume_db += prop.value;
            } else if (prop.name == "Pitch") {
                voice.pitch_cents += prop.value;
            } else if (voice_filters && prop.name == "LPF") {
                accumulate_filter(voice.filters.lowpass.amount, prop.value, maximum);
            } else if (voice_filters && prop.name == "HPF") {
                accumulate_filter(voice.filters.highpass.amount, prop.value, maximum);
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
            } else if (range.name == "Loop" && object == &sound && !voice.infinite) {
                voice.plays = loop_count(voice.plays, union_int(range.min_bits), union_int(range.max_bits));
            }
        }
    }
    for (const wwiser::Object* bus : output_buses(sound)) {
        const NodeView initial = initial_values(*bus);
        const NodeView params = initial.object("BusInitialParams");
        voice.volume_db += params.number_or("VolumeMain", 0);
        voice.filters.lowpass.amount += params.number_or("LPFMain", 0);
        for (const BankProp& prop : bank_props(params)) {
            if (bus_volume_param(prop.name)) {
                voice.volume_db += prop.value;
            } else if (lowpass_param(prop.name)) {
                voice.filters.lowpass.amount += prop.value;
            } else if (highpass_param(prop.name)) {
                voice.filters.highpass.amount += prop.value;
            }
        }
        apply_rtpcs(read_rtpcs(initial.object("InitialRTPC")), voice, bus->root().version(), true);
        apply_states(initial.object("StateChunk"), voice, true);
        apply_bus_eq(*bus, voice);
    }
}

void Picker::apply_bus_eq(const wwiser::Object& bus, Voice& voice) {
    constexpr std::int64_t kParametricEq = 105;
    EffectChain chain = read_effect_chain(initial_values(bus).object("BusInitialFxParams"));
    if (chain.bypass_all) {
        return;
    }
    std::ranges::sort(chain.effects, {}, &EffectSlot::index);
    for (const EffectSlot& slot : chain.effects) {
        if (slot.bypassed || (slot.index >= 0 && slot.index < 4 && chain.bypassed(slot.index))) {
            continue;
        }
        const auto* object = hierarchy_.object(slot.fx_id, bus);
        const PluginLayout* plugin = object ? effect_layout(*object) : nullptr;
        if (!plugin || plugin->id.company != 0 || plugin->id.type != kPluginEffect ||
            plugin->id.number != kParametricEq) {
            continue;
        }
        const auto values = decode_params(*plugin, read_effect(*object).params, object->root().big_endian());
        if (!values) {
            continue;
        }
        // The layout lists five fields per band, then OutputLevel and ProcessLFE.
        const std::size_t bands = (values->size() - 2) / 5;
        for (std::size_t band = 0; band < bands; ++band) {
            const auto fields = std::span(*values).subspan(band * 5, 5);
            const double type = fields[0].value;
            const double gain = fields[1].value;
            const double frequency = fields[2].value;
            const double q = fields[3].value;
            if (fields[4].value != 0 && type >= 0 && type <= static_cast<int>(EqFilterType::Peaking) &&
                std::isfinite(gain) && std::isfinite(frequency) && std::isfinite(q)) {
                const auto filter = static_cast<EqFilterType>(static_cast<int>(type));
                if (gain != 0 || (filter != EqFilterType::LowShelf && filter != EqFilterType::HighShelf &&
                                  filter != EqFilterType::Peaking)) {
                    voice.filters.eq.push_back({filter, frequency, q, gain});
                }
            }
        }
        if (const double output = (*values)[values->size() - 2].value; std::isfinite(output)) {
            voice.volume_db += std::clamp(output, -24.0, 24.0);
        }
    }
}

std::vector<const wwiser::Object*> Picker::output_buses(const wwiser::Object& sound) const {
    std::vector<const wwiser::Object*> buses;
    int levels = 0;
    for (const wwiser::Object* object = &sound; object && levels < kMaxDepth;
         object = hierarchy_.parent(*object), ++levels) {
        const auto id = node_base(*object).integer_or("OverrideBusId", 0);
        if (id == 0) {
            continue;
        }
        for (const wwiser::Object* bus = hierarchy_.object(id, *object);
             bus && wwiser::Hierarchy::is_bus(*bus) && buses.size() < kMaxDepth &&
             std::ranges::find(buses, bus) == buses.end();
             bus = hierarchy_.parent(*bus)) {
            buses.push_back(bus);
        }
        break;
    }
    return buses;
}

void Picker::apply_rtpcs(std::span<const Rtpc> rtpcs, Voice& voice, std::uint32_t bank_version, bool bus) {
    const ParamTest gain = bus ? bus_volume_param : volume_param;
    // Combine curves for the same property before adding its contribution to the voice.
    std::vector<std::pair<std::string, double>> contributions;
    for (const Rtpc& rtpc : rtpcs) {
        if (rtpc.source != RtpcSource::GameParameter ||
            (bus && !gain(rtpc.param) && !lowpass_param(rtpc.param) && !highpass_param(rtpc.param))) {
            continue;
        }
        const double x = use_parameter(rtpc.control_id, rtpc.curve);
        const double value = rtpc_curve_value(rtpc.curve, x);
        if (!std::isfinite(value)) {
            continue;
        }
        const auto existing = std::ranges::find_if(contributions, [&](const auto& contribution) {
            return contribution.first == rtpc.param;
        });
        if (existing == contributions.end()) {
            contributions.emplace_back(rtpc.param, value);
        } else if (rtpc.accumulation_name == "Exclusive") {
            existing->second = value;
        } else if (rtpc.accumulation_name == "Multiply") {
            existing->second *= value;
        } else if (rtpc.accumulation_name == "Maximum" ||
                   (rtpc.accumulation_name == "Filter" && maximum_filter(game_, rtpc.curve.bank_version))) {
            existing->second = std::max(existing->second, value);
        } else if (rtpc.accumulation_name == "Boolean") {
            existing->second = existing->second != 0 || value != 0;
        } else {
            // Legacy banks and missing filter settings retain additive playback.
            existing->second += value;
        }
    }
    const bool filters = bus || has_voice_filters(bank_version);
    const bool maximum = !bus && maximum_filter(game_, bank_version);
    for (const auto& [param, value] : contributions) {
        if (gain(param)) {
            voice.volume_db += value;
        } else if (filters && (bus ? lowpass_param(param) : param == "LPF")) {
            accumulate_filter(voice.filters.lowpass.amount, value, maximum);
        } else if (filters && (bus ? highpass_param(param) : param == "HPF")) {
            accumulate_filter(voice.filters.highpass.amount, value, maximum);
        } else if (param == "Pitch") {
            voice.pitch_cents += value;
        }
    }
}

// Each state group goes to the list; the values of the state set now are added.
void Picker::apply_states(const NodeView& chunk, Voice& voice, bool bus) {
    if (!chunk) {
        return;
    }
    for (const StateGroupUse& group : read_state_chunk(chunk).groups) {
        std::vector<GroupUse::Value> values;
        for (const StateAssignment& state : group.states) {
            values.push_back({state.state_id, nullptr});
        }
        const auto value = use_group(true, group.group_id, values);
        if (follows_changes()) {
            // The pitch it starts with sets the length; apply_state_changes
            // adds the volume and the changes after.
            if (!bus) {
                voice.pitch_cents += state_value(group, pitch_param, group_value_at(true, group.group_id, voice.start));
            }
            continue;
        }
        voice.volume_db += state_value(group, bus ? bus_volume_param : volume_param, value);
        if (bus) {
            voice.filters.lowpass.amount += state_value(group, lowpass_param, value);
            voice.filters.highpass.amount += state_value(group, highpass_param, value);
        } else {
            voice.pitch_cents += state_value(group, pitch_param, value);
            if (chunk.node()->root().version() <= 56) {
                voice.filters.lowpass.amount += state_value(group, lowpass_param, value);
            }
        }
    }
}

// With a history, the volume and the pitch each state group gives a voice
// go by the time: from the value the history starts with, each change over
// its transition time, on music at the sync point of the group.
void Picker::apply_state_changes() {
    if (!follows_changes() && event_state_changes_.empty()) {
        return;
    }
    for (Voice& voice : pick_.voices) {
        apply_state_changes(voice);
    }
}

void Picker::apply_state_changes(Voice& voice) {
    int levels = 0;
    for (const wwiser::Object* object = voice.sound; object && levels < kMaxDepth;
         object = hierarchy_.parent(*object), ++levels) {
        const NodeView chunk = node_base(*object).object("StateChunk");
        if (!chunk) {
            continue;
        }
        for (const StateGroupUse& group : read_state_chunk(chunk).groups) {
            if (!follows_changes() && !event_state_changes_.contains(group.group_id)) {
                continue;
            }
            add_state_curve(*object, group, volume_param, voice.start, voice.volume_db, voice.volume,
                            !follows_changes());
            add_state_curve(*object, group, pitch_param, voice.start, voice.pitch_cents, voice.pitch, true);
        }
    }
    if (voice.sound) {
        for (const wwiser::Object* bus : output_buses(*voice.sound)) {
            for (const StateGroupUse& group : read_state_chunk(initial_values(*bus).object("StateChunk")).groups) {
                if (!follows_changes() && !event_state_changes_.contains(group.group_id)) {
                    continue;
                }
                add_state_curve(*bus, group, bus_volume_param, voice.start, voice.volume_db, voice.volume,
                                !follows_changes());
                auto& lowpass = voice.filters.lowpass;
                auto& highpass = voice.filters.highpass;
                add_state_curve(*bus, group, lowpass_param, voice.start, lowpass.amount, lowpass.states,
                                !follows_changes());
                add_state_curve(*bus, group, highpass_param, voice.start, highpass.amount, highpass.states,
                                !follows_changes());
            }
        }
    }
}

// Pitch is relative to the starting pitch already set by apply_states.
void Picker::add_state_curve(const wwiser::Object& object, const StateGroupUse& group, ParamTest param, double start,
                             double& value, Curve& sum, bool relative) {
    const auto steps = state_steps(object, group, param, start);
    if (steps.size() == 1) {
        if (!relative) {
            value += steps.front().value;
        }
        return;
    }
    const double base = relative ? steps.front().value : 0.0;
    Curve curve;
    for (const StateStep& step : steps) {
        add_ramp(curve, step.at, step.value - base, step.ramp);
    }
    sum = sum_curves(sum, curve);
}

// The value of the group from `from` on: what it has then, and a step at
// each change after.
std::vector<StateStep> Picker::state_steps(const wwiser::Object& object, const StateGroupUse& group, ParamTest param,
                                           double from) {
    std::vector<StateStep> steps{{from, state_value(group, param, group_value_at(true, group.group_id, from)), 0.0}};
    const bool synced =
        object.name().starts_with("CAkMusic") && static_cast<MusicSync>(group.sync_type) != MusicSync::Immediate;
    const auto times = game_.state_transitions.find(group.group_id);
    for (const GroupChange& change : group_changes(true, group.group_id, from)) {
        double time = change.at;
        if (const auto playing = synced ? segment_at(0, change.at) : std::nullopt) {
            const auto point = sync_point(*playing, change.at, group.sync_type, 0);
            if (!point) {
                continue;  // never applies while this music plays
            }
            time = point->second;
        }
        const double ramp = times != game_.state_transitions.end()
                                ? times->second.seconds(change.from.value_or(0), change.to.value_or(0))
                                : 0.0;
        const double value = state_value(group, param, change.to);
        if (time <= steps.back().at) {
            steps.back().value = value;  // a later change at the same sync point wins
        } else if (value != steps.back().value) {
            steps.push_back({time, value, ramp});
        }
    }
    return steps;
}

// What the state gives the property through the group (dB, cents); 0 for a
// state the object doesn't change.
double Picker::state_value(const StateGroupUse& group, ParamTest param, std::optional<std::int64_t> state) const {
    const auto found = std::ranges::find(group.states, state.value_or(0), &StateAssignment::state_id);
    if (found == group.states.end()) {
        return 0;
    }
    double sum = 0;
    for (const StateValue& prop : state_values(*found, hierarchy_).value_or(std::vector<StateValue>{})) {
        if (param(prop.param)) {
            sum += prop.offset();
        }
    }
    return sum;
}

// An endless loop is heard once after everything else has ended, and then
// repeats: the last play of the longest looping sound, or else the last
// round of an endless continuous container.
void Picker::close_loop() {
    const Voice* longest = nullptr;
    double others_end = 0;  // where the sounds that end have ended and all loops have started
    for (const Voice& voice : pick_.voices) {
        if (!voice.infinite || voice.length <= 0) {
            others_end = std::max(others_end, voice.stop());
            continue;
        }
        others_end = std::max(others_end, voice.start);
        if (!longest || voice.period() > longest->period()) {
            longest = &voice;
        }
    }
    if (!longest) {
        pick_.loop = continuous_loop_;
        if (pick_.loop) {  // what would play after the loop is its next round
            for (Voice& voice : pick_.voices) {
                voice.end = std::min(voice.stop(), pick_.loop->end);
            }
            drop_silent_voices();
        }
        return;
    }
    const double period = longest->period();
    const double after = std::max(others_end - longest->start, 0.0);
    auto plays = 1 + std::max(plays_to(*longest, after), 0);
    const double room = kMaxLoopEnd - longest->start - longest->first_round_end();
    plays = std::min(plays, std::max(1, static_cast<int>(room / period) + 1));
    const double end = longest->start + longest->first_round_end() + (plays - 1) * period;
    pick_.loop = LoopRegion{end - period, end};
    for (Voice& voice : pick_.voices) {
        if (voice.infinite && voice.length > 0) {
            voice.plays = std::max(1, plays_to(voice, end - voice.start));
            voice.end = std::min(voice.end.value_or(end), end);
        }
    }
}

}  // namespace wq::pick_detail

namespace wq {

using pick_detail::Picker;

void read_game_settings(std::span<const wwiser::Root* const> banks, GameValues& game) {
    game.parameter_defaults.clear();
    game.parameter_switches.clear();
    game.state_transitions.clear();
    game.maximum_filter_accumulation.reset();
    for (const wwiser::Root* bank : banks) {
        const NodeView settings = NodeView(bank).object("GlobalSettingsChunk");
        if (!settings) {
            continue;
        }
        if (!game.maximum_filter_accumulation) {
            game.maximum_filter_accumulation = read_maximum_filter_accumulation(settings);
        }
        for (const NodeView& item : settings.list("pRTPCMgr").items()) {
            game.parameter_defaults.try_emplace(item.integer_or("RTPC_ID", 0), item.number_or("fValue", 0));
        }
        for (SwitchOnParameter& group : read_switch_parameters(settings)) {
            if (group.source == RtpcSource::GameParameter) {
                game.parameter_switches.try_emplace(group.group_id, std::move(group));
            }
        }
        for (auto& [group, times] : read_state_transitions(settings)) {
            game.state_transitions.try_emplace(group, std::move(times));
        }
    }
}

Pick pick_sound(const wwiser::Hierarchy& hierarchy, const wwiser::Object& start, const GameValues& game,
                const MediaLength& media_length, PickMemory& memory, std::span<const GameChange> history) {
    return Picker(hierarchy, game, media_length, memory, history).run(start);
}

}  // namespace wq
