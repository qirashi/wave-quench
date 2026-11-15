#include "core/paths.h"
#include "project/project_builder.h"
#include "project/property_rules.h"

#include <wwiser/hierarchy.h>
#include <wwiser/wem.h>

#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <utility>

// The Actor-Mixer Hierarchy: sounds, containers and actor-mixers, one work
// The Positioning, Auxiliary Sends and Advanced Settings of an audio object.

namespace wq::project {
namespace {

// Flags of a path point: the first point is marked, the others are 0.
constexpr std::int64_t kFirstPathPointFlags = 12;
constexpr std::int64_t kDefaultPathDuration = 5000;  // ms

// A project coordinate for a bank one: the bank gets float(float(p) * float(scale)),
// so p is the float near bank / scale that gives the bank value back.
double unscaled(double bank, double scale) {
    if (scale == 1) {
        return bank;
    }
    const auto target = static_cast<float>(bank);
    const auto factor = static_cast<float>(scale);
    const auto start = static_cast<float>(bank / scale);
    constexpr int kSteps = 16;  // ulps tried on each side
    float up = start;
    float down = start;
    for (int i = 0; i <= kSteps; ++i) {
        if (up * factor == target) {
            return up;
        }
        if (down * factor == target) {
            return down;
        }
        up = std::nextafter(up, std::numeric_limits<float>::infinity());
        down = std::nextafter(down, -std::numeric_limits<float>::infinity());
    }
    return bank / scale;
}

// <Path2D>: the bank's height (Y) is the project's ZPos. Times are absolute,
// so LinearTime is off and the points keep their own spacing.
ProjectObject path_object(const AutomationPath& path, std::size_t index, double scale, const Guid& owner) {
    ProjectObject out("Path2D", std::format("Path {}", index + 1),
                    Guid::ranked(std::format("path:{}:{}", owner.text(), index), static_cast<std::uint16_t>(index)));
    std::int64_t time = 0;
    XmlElement points("PointList");
    for (std::size_t i = 0; i < path.vertices.size(); ++i) {
        const PathVertex& vertex = path.vertices[i];
        XmlElement& point = points.add("Point");
        point.add("XPos").text(real_text(unscaled(vertex.x, scale)));
        point.add("YPos").text(real_text(unscaled(vertex.z, scale)));
        point.add("ZPos").text(real_text(unscaled(vertex.y, scale)));
        point.add("Flags").text(std::to_string(i == 0 ? kFirstPathPointFlags : 0));
        point.add("Time").text(std::to_string(time));
        if (i + 1 < path.vertices.size()) {
            time += vertex.duration_ms;
        }
    }
    if (time != kDefaultPathDuration) {
        out.set("Duration", PropType::Uint32, time);
    }
    out.set("LinearTime", PropType::Bool, false);
    for (const auto& [name, range] :
         {std::pair{"RandomX", path.x_range}, std::pair{"RandomY", path.y_range}, std::pair{"RandomZ", path.z_range}}) {
        if (range != 0) {
            out.set(name, PropType::Real64, unscaled(range, scale));
        }
    }
    out.section("PointList") = std::move(points);
    return out;
}

// <Position> of PositioningInfo: how the paths are played, and the paths.
ProjectObject position_object(const PositionAutomation& automation, double scale, const Guid& owner) {
    ProjectObject out("Position", "", Guid::from_key(std::format("position:{}", owner.text())));
    if (automation.random) {
        out.set("PlayMechanismRandomOrSequence", PropType::Int16, std::int64_t{1});
    }
    if (automation.continuous) {
        out.set("PlayMechanismStepOrContinuous", PropType::Int16, std::int64_t{0});
    }
    if (automation.new_path_each_sound) {
        out.set("NewPathForEachSound", PropType::Bool, true);
    }
    if (!automation.looping) {
        out.set("PlayMechanismLoop", PropType::Bool, false);
    }
    if (automation.transition_ms != 1000) {
        out.set("PlayMechanismTransitionTime", PropType::Real64, static_cast<double>(automation.transition_ms) / 1000.0);
    }
    for (std::size_t i = 0; i < automation.paths.size(); ++i) {
        out.add_child(path_object(automation.paths[i], i, scale, owner));
    }
    return out;
}

}  // namespace

void ProjectBuilder::apply_positioning(const NodeView& positioning, const NodeView& params,
                                       const std::vector<Rtpc>& rtpcs, ProjectObject& out, std::int64_t id) {
    const NodeView bits = bit_fields(positioning, "uBitsPositioning");
    const bool own = bits.integer_or("bPositioningInfoOverrideParent", 0) != 0;
    if (own) {
        set_flag(out, "OverridePositioning", true);
    }
    // Without listener relative routing the bank has no 3D settings.
    if (own && bits.integer_or("bHasListenerRelativeRouting", 1) == 0) {
        set_flag(out, "ListenerRelativeRouting", false);
    }
    std::vector<Rtpc> pan_rtpcs;
    std::ranges::copy_if(rtpcs, std::back_inserter(pan_rtpcs),
                         [](const Rtpc& rtpc) { return panner_parameter(rtpc.param_id, rtpc.param).has_value(); });
    const auto panner = bits.integer_or("ePannerType", 0);
    if (panner != 0 || !pan_rtpcs.empty()) {
        // Balance-fade needs its panner object with the 2D position; RTPCs
        // on the 2D position are on that object too.
        if (panner != 0) {
            set_int(out, "SpeakerPanning", PropType::Int16, 1);
        }
        if (panner > 1) {
            note(Text::ExportPannerReplaced);
        }
        ProjectObject pan("Panner", "", Guid::from_key(std::format("panner:{}", out.id().text())));
        apply_rtpcs(pan_rtpcs, pan, panner_parameter);
        for (const BankProp& prop : bank_props(params)) {
            if (prop.name == "PAN_LR" && prop.value != 0) {
                pan.set("PanX", PropType::Real64, prop.value);
            } else if (prop.name == "PAN_FR" && prop.value != 0) {
                pan.set("PanY", PropType::Real64, prop.value);
            }
        }
        out.section("PositioningInfo").add(pan.to_xml());
    }
    const NodeView bits_3d = bit_fields(positioning, "uBits3d");
    if (!bits_3d) {
        return;  // inherited, or no listener relative routing: no 3D settings
    }
    if (const auto automation = read_position_automation(positioning)) {
        set_int(out, "3DPosition", PropType::Int16, bits.integer_or("e3DPositionType", 0));
        out.section("PositioningInfo").add(position_object(*automation, path_scale(id), out.id()).to_xml());
        ++report_.paths;
    }
    if (const auto mode = bits_3d.integer_or("eSpatializationMode", 0); mode != 0) {
        set_int(out, "3DSpatialization", PropType::Int16, mode);
    }
    if (bits_3d.integer_or("bEnableAttenuation", 1) == 0) {
        set_flag(out, "EnableAttenuation", false);
    }
    if (bits_3d.integer_or("bHoldEmitterPosAndOrient", 0) != 0) {
        set_flag(out, "HoldEmitterPositionOrientation", true);
    }
    if (bits_3d.integer_or("bHoldListenerOrient", 0) != 0) {
        set_flag(out, "HoldListenerOrientation", true);
    }
    if (bits_3d.integer_or("bEnableDiffraction", 0) != 0) {
        set_flag(out, "EnableDiffraction", true);
    }
}

void ProjectBuilder::apply_aux(const NodeView& aux, ProjectObject& out) {
    // v90+: one byte; bits 0 and 1 aren't named in the library tables.
    const bool old_layout = aux.field("bOverrideGameAuxSends") != nullptr;
    const bool override_game = old_layout ? aux.integer_or("bOverrideGameAuxSends", 0) != 0 : aux.flag("byBitVector", 0);
    const bool use_game = old_layout ? aux.integer_or("bUseGameAuxSends", 0) != 0 : aux.flag("byBitVector", 1);
    const NodeView bits = bit_fields(aux, "byBitVector");
    const bool override_user = old_layout ? aux.integer_or("bOverrideUserAuxSends", 0) != 0
                                          : bits.integer_or("bOverrideUserAuxSends", 0) != 0;
    if (override_game) {
        set_flag(out, "OverrideGameAuxSends", true);
    }
    if (use_game) {
        set_flag(out, "UseGameAuxSends", true);
    }
    if (override_user) {
        set_flag(out, "OverrideUserAuxSends", true);
    }
    if (bits.integer_or("bOverrideReflectionsAuxBus", 0) != 0) {
        set_flag(out, "OverrideEarlyReflections", true);
    }
    const std::vector<std::int64_t> sends = aux.integers("auxID");
    for (std::size_t i = 0; i < sends.size(); ++i) {
        if (sends[i] == 0) {
            continue;
        }
        if (const auto ref = bus_ref(sends[i])) {
            out.reference(std::format("UserAuxSend{}", i), *ref);
        }
    }
    if (const auto reflections = aux.integer_or("reflectionsAuxBus", 0); reflections != 0) {
        if (const auto ref = bus_ref(reflections)) {
            out.reference("ReflectionsAuxSend", *ref);
        }
    }
}

void ProjectBuilder::apply_advanced(const NodeView& advanced, ProjectObject& out) {
    if (!advanced) {
        return;
    }
    const NodeView limits = bit_fields(advanced, "byBitVector", 0);
    if (limits.integer_or("bKillNewest", 0) != 0) {
        set_int(out, "MaxReachedBehavior", PropType::Int16, 1);
    }
    if (limits.integer_or("bUseVirtualBehavior", 0) != 0) {
        set_int(out, "OverLimitBehavior", PropType::Int16, 1);
    }
    if (limits.integer_or("bIgnoreParentMaxNumInst", 0) != 0) {
        set_flag(out, "IgnoreParentMaxSoundInstance", true);
    }
    if (limits.integer_or("bIsVVoicesOptOverrideParent", 0) != 0) {
        set_flag(out, "OverrideVirtualVoice", true);
    }
    // Bit 2 has no name in the library: "Globally" playback limit (checked
    // by building a project with IsGlobalLimit in 2019.2).
    if (advanced.flag("byBitVector", 2, 0)) {
        set_int(out, "IsGlobalLimit", PropType::Int16, 1);
    }
    if (const auto queue = advanced.integer_or("eVirtualQueueBehavior", 1); queue != 1) {
        set_int(out, "VirtualVoiceQueueBehavior", PropType::Int16, queue);
    }
    if (const auto instances = advanced.integer_or("u16MaxNumInstance", 0); instances > 0) {
        set_flag(out, "UseMaxSoundPerInstance", true, true);
        set_int(out, "MaxSoundPerInstance", PropType::Int16, instances, true);
    }
    if (const auto below = advanced.integer_or("eBelowThresholdBehavior", 0); below != 0) {
        set_int(out, "BelowThresholdBehavior", PropType::Int16, below);
    }
    const NodeView hdr = bit_fields(advanced, "byBitVector", 1);
    if (hdr.integer_or("bOverrideHdrEnvelope", 0) != 0) {
        set_flag(out, "OverrideHdrEnvelope", true);
    }
    if (hdr.integer_or("bOverrideAnalysis", 0) != 0) {
        set_flag(out, "OverrideAnalysis", true);
    }
    if (hdr.integer_or("bNormalizeLoudness", 0) != 0) {
        set_flag(out, "EnableLoudnessNormalization", true);
    }
    if (hdr.integer_or("bEnableEnvelope", 0) != 0) {
        set_flag(out, "HdrEnableEnvelope", true);
    }
}

}  // namespace wq::project
