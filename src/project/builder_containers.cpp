#include "core/paths.h"
#include "project/project_builder.h"

#include <wwiser/hierarchy.h>
#include <wwiser/wem.h>

#include <cstdint>
#include <utility>

// The Actor-Mixer Hierarchy: sounds, containers and actor-mixers, one work
// Random/Sequence and Switch containers.

namespace wq::project {
namespace {

// Playlist transition modes: bank AkTransitionMode -> project PlayMechanismSpecialTransitionsType.
std::int64_t transition_type(std::int64_t bank_mode) {
    switch (bank_mode) {
        case 1: return 0;  // cross-fade (amp)
        case 2: return 4;  // cross-fade (power)
        case 3: return 1;  // delay
        case 4: return 2;  // sample accurate
        case 5: return 3;  // trigger rate
        default: return 0;
    }
}

}  // namespace

void ProjectBuilder::apply_random_sequence(std::int64_t id, const NodeView& initial, ProjectObject& out) {
    const bool sequence = initial.integer_or("eMode", 0) == 1;
    if (sequence) {
        set_int(out, "RandomOrSequence", PropType::Int16, 0);
    }
    // Kept in sequence mode too: the bank stores the random settings anyway.
    if (initial.integer_or("eRandomMode", 0) == 1) {
        set_int(out, "NormalOrShuffle", PropType::Int16, 0);
    }
    const auto avoid = initial.integer_or("wAvoidRepeatCount", 1);
    if (avoid == 0) {
        set_flag(out, "RandomAvoidRepeating", false);
    } else if (avoid != 1) {
        set_int(out, "RandomAvoidRepeatingCount", PropType::Int32, avoid);
    }

    const auto loops = initial.integer_or("sLoopCount", 1);
    if (loops != 1) {
        set_flag(out, "PlayMechanismLoop", true);
        if (loops > 1) {
            set_int(out, "PlayMechanismInfiniteOrNumberOfLoops", PropType::Int16, 0);
            set_int(out, "PlayMechanismLoopCount", PropType::Int32, loops);
        }
    }
    const auto loop_min = initial.integer_or("sLoopModMin", 0);
    const auto loop_max = initial.integer_or("sLoopModMax", 0);
    if (loop_min != 0 || loop_max != 0) {
        set_random(out, "PlayMechanismLoopCount", PropType::Int32, std::int64_t{2}, static_cast<double>(loop_min),
                   static_cast<double>(loop_max));
    }
    if (const auto mode = initial.integer_or("eTransitionMode", 0); mode != 0) {
        set_flag(out, "PlayMechanismSpecialTransitions", true);
        if (const auto type = transition_type(mode); type != 0) {
            set_int(out, "PlayMechanismSpecialTransitionsType", PropType::Int16, type);
        }
    }
    // Stored even with the transitions off.
    if (const double seconds = initial.number_or("fTransitionTime", 1000) / 1000.0; seconds != 1) {
        set_real(out, "PlayMechanismSpecialTransitionsValue", seconds);
    }
    // Random offset of the transition duration (Randomizer), ms in the bank.
    const double mod_min = initial.number_or("fTransitionTimeModMin", 0) / 1000.0;
    const double mod_max = initial.number_or("fTransitionTimeModMax", 0) / 1000.0;
    if (mod_min != 0 || mod_max != 0) {
        set_random(out, "PlayMechanismSpecialTransitionsValue", PropType::Real64,
                   initial.number_or("fTransitionTime", 1000) / 1000.0, mod_min, mod_max);
    }

    const NodeView bits = bit_fields(initial, "byBitVector");
    if (bits.integer_or("bIsContinuous", 0) != 0) {
        set_int(out, "PlayMechanismStepOrContinuous", PropType::Int16, 0);
    }
    if (bits.integer_or("bIsGlobal", 1) == 0) {
        set_int(out, "GlobalOrPerObject", PropType::Int16, 0);
    }
    if (bits.integer_or("bResetPlayListAtEachPlay", 1) == 0) {
        set_flag(out, "PlayMechanismResetPlaylistEachPlay", false);
    }
    if (bits.integer_or("bIsRestartBackward", 0) != 0) {
        set_int(out, "RestartBeginningOrBackward", PropType::Int16, 0);
    }

    // Random containers keep the playlist too: its order is written in the bank.
    XmlElement playlist("Playlist");
    for (const NodeView& item : initial.object("CAkPlayList").list("pItems").items()) {
        const std::int64_t child = item.integer_or("ulPlayID", 0);
        const double weight = item.number_or("weight", 50000) / 1000.0;
        if (!sequence && weight != 50) {
            weights_[child] = weight;
        }
        if (const auto ref = child_ref(id, child)) {
            playlist.add(object_ref({ref->name, ref->id, std::nullopt}, "ItemRef"));
        }
    }
    if (playlist.has_children()) {
        out.section("Playlist") = std::move(playlist);
    }
}

void ProjectBuilder::apply_switch(std::int64_t id, const NodeView& initial, ProjectObject& out) {
    const std::int64_t group = initial.integer_or("ulGroupID", 0);
    const bool states = initial.integer_or("eGroupType", 0) == 1;
    auto value_ref = [&](std::int64_t value) { return states ? state_ref(group, value) : switch_ref(group, value); };

    if (const auto ref = group_ref(group, states)) {
        out.reference("SwitchGroupOrStateGroup", *ref);
    }
    if (const auto value = initial.integer_or("ulDefaultSwitch", 0); value != 0) {
        if (const auto ref = value_ref(value)) {
            out.reference("DefaultSwitchOrState", *ref);
        }
    }
    if (initial.integer_or("bIsContinuousValidation", 0) != 0) {
        set_int(out, "SwitchBehavior", PropType::Int16, 1);
    }

    XmlElement& info = out.section("GroupingInfo");
    XmlElement behaviors("GroupingBehaviorList");
    for (const NodeView& params : initial.list("rParams").items()) {
        const auto child = child_ref(id, params.integer_or("ulNodeID", 0));
        if (!child) {
            continue;
        }
        XmlElement& behavior = behaviors.add("GroupingBehavior");
        behavior.add(object_ref({child->name, child->id, std::nullopt}, "ItemRef"));
        std::vector<Property> settings;
        const NodeView first = bit_fields(params, "byBitVector", 0);
        if (first.integer_or("bIsFirstOnly", 0) != 0) {
            settings.push_back({"FirstOccurenceOnly", PropType::Bool, true});
        }
        if (first.integer_or("bContinuePlayback", first.integer_or("bContinueAcrossSwitch", 0)) != 0) {
            settings.push_back({"ContinuePlay", PropType::Bool, true});
        }
        // Bank: 0 play to end, 1 stop. Project: 0 stop (the default), 1 play to end.
        if (bit_fields(params, "byBitVector", 1).integer_or("eOnSwitchMode", 1) == 0) {
            settings.push_back({"OnSwitchChange", PropType::Int16, std::int64_t{1}});
        }
        if (const double fade = params.number_or("FadeInTime", 0); fade != 0) {
            settings.push_back({"FadeInTime", PropType::Real64, fade / 1000.0, true});
        }
        if (const double fade = params.number_or("FadeOutTime", 0); fade != 0) {
            settings.push_back({"FadeOutTime", PropType::Real64, fade / 1000.0, true});
        }
        if (!settings.empty()) {
            XmlElement& list = behavior.add("PropertyList");
            for (const Property& property : settings) {
                list.add(property_xml(property));
            }
        }
    }
    if (behaviors.has_children()) {
        info.add(std::move(behaviors));
    }

    // The authoring tool writes no assignment for a switch without objects, and refuses
    // to load an empty <ItemList/>.
    std::vector<XmlElement> groupings;
    for (const NodeView& package : initial.list("SwitchList").items()) {
        const auto value = value_ref(package.integer_or("ulSwitchID", 0));
        if (!value) {
            continue;
        }
        XmlElement grouping("Grouping");
        grouping.add(object_ref({value->name, value->id, std::nullopt}, "SwitchRef"));
        XmlElement& items = grouping.add("ItemList");
        for (const std::int64_t node : package.object("NodeList").integers("NodeID")) {
            if (const auto ref = child_ref(id, node)) {
                items.add(object_ref({ref->name, ref->id, std::nullopt}, "ItemRef"));
            }
        }
        if (items.has_children()) {
            groupings.push_back(std::move(grouping));
        }
    }
    if (!groupings.empty()) {
        XmlElement& list = info.add("GroupingList");
        for (XmlElement& grouping : groupings) {
            list.add(std::move(grouping));
        }
    }
}

}  // namespace wq::project
