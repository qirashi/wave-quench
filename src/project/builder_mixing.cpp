#include "project/curves.h"
#include "project/project_builder.h"
#include "project/property_rules.h"

#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <unordered_set>
#include <utility>

// Master-Mixer Hierarchy, attenuations, game syncs, conversion settings and
// audio devices: one Default Work Unit each.

namespace wq::project {
namespace {

const std::string kDefault(kDefaultWorkUnit);

// Attenuation curves in the order of the bank's curveToUse[].
struct CurveSlot {
    std::string_view usage;  // element in CurveUsageInfoList
    std::string_view name;   // of its Curve
    int flags;               // Curve "Flags" property, as projects have it
    bool can_use_dry;        // may share the dry volume curve
};

constexpr std::array kCurveSlots = {
    CurveSlot{"VolumeDryUsage", "VolumeDry", 3, false},
    CurveSlot{"VolumeWetGameUsage", "VolumeWetGame", 3, true},
    CurveSlot{"VolumeWetUserUsage", "VolumeWetUser", 3, true},
    CurveSlot{"LowPassFilterUsage", "LowPassFilter", 65537, false},
    CurveSlot{"HighPassFilterUsage", "HighPassFilter", 65537, false},
    CurveSlot{"SpreadUsage", "Spread", 1, false},
    CurveSlot{"FocusUsage", "Focus", 1, false},
    CurveSlot{"ObstructionVolumeUsage", "ObstructionVolume", 3, false},
    CurveSlot{"ObstructionLPFUsage", "ObstructionLPF", 65537, false},
    CurveSlot{"ObstructionHPFUsage", "ObstructionHPF", 65537, false},
    CurveSlot{"OcclusionVolumeUsage", "OcclusionVolume", 3, false},
    CurveSlot{"OcclusionLPFUsage", "OcclusionLPF", 65537, false},
    CurveSlot{"OcclusionHPFUsage", "OcclusionHPF", 65537, false},
    CurveSlot{"DiffractionVolumeUsage", "DiffractionVolume", 3, false},
    CurveSlot{"DiffractionLPFUsage", "DiffractionLPF", 65537, false},
    CurveSlot{"DiffractionHPFUsage", "DiffractionHPF", 65537, false},
    CurveSlot{"TransmissionVolumeUsage", "TransmissionVolume", 3, false},
    CurveSlot{"TransmissionLPFUsage", "TransmissionLPF", 65537, false},
    CurveSlot{"TransmissionHPFUsage", "TransmissionHPF", 65537, false},
};
constexpr std::size_t kDistanceCurveSlots = 7;

constexpr std::array kDualShelfCurveSlots = {
    CurveSlot{"VolumeDryUsage", "VolumeDry", 3, false},
    CurveSlot{"VolumeWetGameUsage", "VolumeWetGame", 3, true},
    CurveSlot{"VolumeWetUserUsage", "VolumeWetUser", 3, true},
    CurveSlot{"LowPassFilterUsage", "LowPassFilter", 65537, false},
    CurveSlot{"HighPassFilterUsage", "HighPassFilter", 65537, false},
    CurveSlot{"DualShelfUsage", "DualShelf", 3, false},
    CurveSlot{"SpreadUsage", "Spread", 1, false},
    CurveSlot{"FocusUsage", "Focus", 1, false},
    CurveSlot{"ObstructionVolumeUsage", "ObstructionVolume", 3, false},
    CurveSlot{"ObstructionLPFUsage", "ObstructionLPF", 65537, false},
    CurveSlot{"ObstructionHPFUsage", "ObstructionHPF", 65537, false},
    CurveSlot{"ObstructionDSFUsage", "ObstructionDSF", 3, false},
    CurveSlot{"OcclusionVolumeUsage", "OcclusionVolume", 3, false},
    CurveSlot{"OcclusionLPFUsage", "OcclusionLPF", 65537, false},
    CurveSlot{"OcclusionHPFUsage", "OcclusionHPF", 65537, false},
    CurveSlot{"OcclusionDSFUsage", "OcclusionDSF", 3, false},
    CurveSlot{"DiffractionVolumeUsage", "DiffractionVolume", 3, false},
    CurveSlot{"DiffractionLPFUsage", "DiffractionLPF", 65537, false},
    CurveSlot{"DiffractionHPFUsage", "DiffractionHPF", 65537, false},
    CurveSlot{"DiffractionDSFUsage", "DiffractionDSF", 3, false},
    CurveSlot{"TransmissionVolumeUsage", "TransmissionVolume", 3, false},
    CurveSlot{"TransmissionLPFUsage", "TransmissionLPF", 65537, false},
    CurveSlot{"TransmissionHPFUsage", "TransmissionHPF", 65537, false},
    CurveSlot{"TransmissionDSFUsage", "TransmissionDSF", 3, false},
};
constexpr std::size_t kDualShelfDistanceSlots = 8;

// Wwise 2025 inserts High/Dual Shelf after HPF in the distance and four environmental groups.
std::int64_t curve_index(const NodeView& initial, std::size_t slot, bool with_dual_shelf) {
    const bool bank_has_dual_shelf = initial.node()->root().version() > 154;
    if (with_dual_shelf) {
        const std::int64_t missing = slot < kDualShelfDistanceSlots ? -1 : -2;
        if (bank_has_dual_shelf) {
            return initial.integer_or(std::format("curveToUse[{}]", slot), missing);
        }
        // Map the 19 legacy slots into the 24-slot Dual Shelf layout; DSF slots have no source.
        constexpr std::array<int, kDualShelfCurveSlots.size()> from_legacy{
            0, 1, 2, 3, 4, -1, 5, 6, 7, 8, 9, -1, 10, 11, 12, -1, 13, 14, 15, -1, 16, 17, 18, -1};
        const int source = from_legacy[slot];
        return source < 0 ? missing : initial.integer_or(std::format("curveToUse[{}]", source), missing);
    }
    constexpr std::array<std::size_t, kCurveSlots.size()> kDualShelfSlotIndices{0,  1,  2,  3,  4,  6,  7,  8,  9, 10,
                                                                                 12, 13, 14, 16, 17, 18, 20, 21, 22};
    const auto source = bank_has_dual_shelf ? kDualShelfSlotIndices[slot] : slot;
    return initial.integer_or(std::format("curveToUse[{}]", source), slot < kDistanceCurveSlots ? -1 : -2);
}

std::string_view conversion_name(std::int64_t codec) {
    switch (codec) {
        case 1: return "PCM";
        case 2: return "ADPCM";
        case 4: return "Default Conversion Settings";  // Vorbis
        case 19: return "Opus";
        case 20: return "WEM Opus";
        default: return {};
    }
}

std::string_view codec_plugin(std::int64_t codec) {
    switch (codec) {
        case 1: return "PCM";
        case 2: return "ADPCM";
        case 4: return "Vorbis";
        case 19: return "Opus";
        case 20: return "WEM Opus (Experimental)";
        default: return {};
    }
}

constexpr std::uint32_t kNoneState = 748895195;  // FNV of "none"

// Audio device plugins (fxID >> 16); Wwise Motion is the game's Default_Motion_Device.
std::string_view device_plugin(std::int64_t plugin) {
    switch (plugin) {
        case 174: return "System";
        case 181: return "No Output";
        case 507: return "Wwise Motion";
        default: return {};
    }
}

std::int64_t device_fx(const wwiser::Object& device) {
    return initial_values(device).integer_or("fxID", 0);
}

}  // namespace

// ------------------------------------------------------------------ identities

void ProjectBuilder::assign_mixing_identities() {
    const Guid busses_unit = work_unit_id(busses_category(options_.version), kDefault);
    NameScope bus_scope;
    // The authoring tool adds a "Master Audio Bus" of its own when none has that name:
    // with the same id as the bank's master, both end up in Init.bnk.
    // It finds it by the GUID every project gives it (Factory Assets refer to it).
    const std::string master_name = "Master Audio Bus";
    std::int64_t master_id = wwiser::fnv::hash(master_name);
    // Wwise 2025 renamed the factory bus but kept its GUID. Keep the source ID for
    // reference lookup and give the older authoring tool its expected name and GUID.
    const std::int64_t main_id = wwiser::fnv::hash("Main Audio Bus");
    if (std::ranges::find(missing_busses_, master_id) == missing_busses_.end() &&
        std::ranges::none_of(busses_, [&](const auto* bus) { return id_of(*bus) == master_id; }) &&
        std::ranges::any_of(busses_, [&](const auto* bus) {
            return bus->root().version() > 154 && bus->name() == "CAkBus" && id_of(*bus) == main_id &&
                   initial_values(*bus).integer_or("OverrideBusId", -1) == 0;
        })) {
        master_id = main_id;
    }
    const Guid master_guid = Guid::parse("{1514A4D8-1DA6-412A-A17E-75CA0C2149F3}").value_or(Guid::from_key("bus:master"));
    auto bus_name = [&](std::int64_t id) { return id == master_id ? master_name : hashed_name(id); };
    auto bus_guid = [&](std::int64_t id) { return id == master_id ? master_guid : Guid::from_key(std::format("bus:{}", id)); };
    for (const wwiser::Object* bus : busses_) {
        const std::int64_t id = id_of(*bus);
        busses_ids_[id] = {bus_scope.take(bus_name(id), id), bus_guid(id), busses_unit};
    }

    // Busses the banks use but no open bank defines (Init.bnk not open): a
    // bus with a name of the same hash keeps their ID in the built banks.
    std::erase_if(missing_busses_, [&](std::int64_t id) { return busses_ids_.contains(id); });
    for (const std::int64_t id : missing_busses_) {
        busses_ids_[id] = {bus_scope.take(bus_name(id), id), bus_guid(id), busses_unit};
    }

    const Guid attenuations_unit = work_unit_id(kAttenuations, kDefault);
    NameScope attenuation_scope;
    for (const wwiser::Object* attenuation : attenuations_) {
        const std::int64_t id = id_of(*attenuation);
        attenuation_ids_[id] = {attenuation_scope.take(object_name(id), id),
                                Guid::from_key(std::format("attenuation:{}", id)), attenuations_unit};
    }

    NameScope state_scope;
    for (const auto& [id, group] : state_groups_) {
        auto name = state_scope.take(hashed_name(id), id);
        const auto states_unit = report_work_unit_id(kStates, kDefault, id, name);
        state_group_ids_[id] = {std::move(name), Guid::from_key(std::format("stategroup:{}", id)), states_unit};
        NameScope values;
        state_ids_[{id, kNoneState}] = {values.take("None", 0),
                                        Guid::from_key(std::format("state:{}:none", id)), states_unit};
        for (const std::int64_t value : group.values) {
            if (value != kNoneState) {
                state_ids_[{id, value}] = {values.take(hashed_name(value), value),
                                           Guid::from_key(std::format("state:{}:{}", id, value)), states_unit};
            }
        }
    }

    NameScope switch_scope;
    for (const auto& [id, group] : switch_groups_) {
        auto name = switch_scope.take(hashed_name(id), id);
        const auto switches_unit = report_work_unit_id(kSwitches, kDefault, id, name);
        switch_group_ids_[id] = {std::move(name), Guid::from_key(std::format("switchgroup:{}", id)), switches_unit};
        NameScope values;
        for (const std::int64_t value : group.values) {
            switch_ids_[{id, value}] = {values.take(hashed_name(value), value),
                                        Guid::from_key(std::format("switch:{}:{}", id, value)), switches_unit};
        }
    }

    NameScope param_scope;
    for (const auto& [id, param] : game_params_) {
        auto name = param_scope.take(hashed_name(id), id);
        const auto params_unit = report_work_unit_id(kGameParameters, kDefault, id, name);
        game_param_ids_[id] = {std::move(name), Guid::from_key(std::format("gameparameter:{}", id)), params_unit};
    }

    NameScope trigger_scope;
    for (const std::int64_t id : triggers_) {
        if (id != 0) {
            auto name = trigger_scope.take(hashed_name(id), id);
            const auto triggers_unit = report_work_unit_id(kTriggers, kDefault, id, name);
            trigger_ids_[id] = {std::move(name), Guid::from_key(std::format("trigger:{}", id)), triggers_unit};
        }
    }

    const Guid conversions_unit = work_unit_id(kConversions, kDefault);
    codecs_.insert(4);  // the default conversion always exists
    for (const std::int64_t codec : codecs_) {
        if (const std::string_view name = conversion_name(codec); !name.empty()) {
            conversion_ids_[codec] = {std::string(name), Guid::from_key(std::format("conversion:{}", codec)),
                                      conversions_unit};
        } else {
            note(Text::ExportUnknownCodec, codec);
        }
    }
    model_.default_conversion = conversion_ids_.at(4).id;
    const Guid devices_unit = work_unit_id(devices_category(options_.version), kDefault);
    NameScope device_scope;
    for (const wwiser::Object* device : devices_) {
        const std::int64_t id = id_of(*device);
        if (device_plugin(device_fx(*device) >> 16).empty()) {
            note(Text::ExportOutputDeviceNotCarried, std::format("{:X}", device_fx(*device) >> 16));
            continue;
        }
        device_ids_[id] = {device_scope.take(hashed_name(id), id), Guid::from_key(std::format("device:{}", id)),
                           devices_unit};
    }
    const auto system = device_ids_.find(wwiser::fnv::hash("system"));
    system_device_ = system != device_ids_.end()
                         ? system->second
                         : Identity{device_scope.take("System", 0), Guid::from_key("device:system"), devices_unit};
    for (const wwiser::Object* bus : busses_) {
        if (bus->name() == "CAkBus" && initial_values(*bus).integer_or("OverrideBusId", 0) == 0) {
            master_bus_ = busses_ids_.at(id_of(*bus));
            break;
        }
    }
    if (!master_bus_) {
        if (const auto used = busses_ids_.find(master_id); used != busses_ids_.end()) {
            // The banks name the master bus itself: it is not a placeholder.
            master_bus_ = used->second;
            std::erase(missing_busses_, master_id);
        } else {
            master_bus_ = Identity{bus_scope.take(master_name, 0), master_guid, busses_unit};
        }
    }
}

std::optional<ObjectRef> ProjectBuilder::bus_ref(std::int64_t id) const {
    const auto it = busses_ids_.find(id);
    return it == busses_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

// New ENVS chunks refer to a CAkAttenuation instead of storing the project curves inline.
std::vector<ObsOccCurve> environment_curves(const NodeView& initial) {
    std::vector<ObsOccCurve> result;
    const auto curves = initial.list("curves").items();
    std::size_t slot = kDistanceCurveSlots;
    for (auto input : {ObsOccInput::Obstruction, ObsOccInput::Occlusion}) {
        for (auto output : {ObsOccOutput::Volume, ObsOccOutput::Lowpass, ObsOccOutput::Highpass}) {
            const auto index = curve_index(initial, slot++, false);
            ObsOccCurve entry{input, output, false, {}};
            if (index >= 0 && static_cast<std::size_t>(index) < curves.size()) {
                entry.curve = read_curve(curves[static_cast<std::size_t>(index)]);
                entry.enabled = !entry.curve.points.empty();
            }
            result.push_back(std::move(entry));
        }
    }
    return result;
}

double attenuation_radius(const NodeView& attenuation_initial) {
    if (!attenuation_initial) {
        return 0;
    }
    const auto curves = attenuation_initial.list("curves").items();
    double radius = 0;
    const auto include_curve = [&radius](const NodeView& curve) {
        for (const auto& point : curve.list("pRTPCMgr").items()) {
            radius = std::max(radius, point.number_or("From", 0));
        }
    };
    if (const auto version = attenuation_initial.node()->root().version(); version > 141) {
        const bool has_dual_shelf = version > 154;
        const std::size_t count = has_dual_shelf ? kDualShelfDistanceSlots : kDistanceCurveSlots;
        for (std::size_t slot = 0; slot < count; ++slot) {
            const auto index = curve_index(attenuation_initial, slot, has_dual_shelf);
            if (index >= 0 && static_cast<std::size_t>(index) < curves.size()) {
                include_curve(curves[static_cast<std::size_t>(index)]);
            }
        }
    } else {
        std::ranges::for_each(curves, include_curve);
    }
    return radius;
}

double ProjectBuilder::path_scale(std::int64_t id) const {
    constexpr double kPathRange = 100;  // project points are within ±100
    for (std::int64_t current = id;;) {
        const wwiser::Object* obj = workspace_.hierarchy().object(current);
        if (obj == nullptr) {
            return 1;
        }
        const NodeView base = node_base(*obj);
        for (const BankProp& prop : bank_props(base.object("NodeInitialParams"))) {
            if (prop.name != "AttenuationID") {
                continue;
            }
            const wwiser::Object* attenuation = workspace_.hierarchy().object(std::llround(prop.value));
            const double radius = attenuation != nullptr ? attenuation_radius(initial_values(*attenuation)) : 0;
            return radius > 0 ? radius / kPathRange : 1;
        }
        // The attenuation is part of the positioning: an object with its own
        // positioning doesn't take its parent's.
        const NodeView bits(base.object("PositioningParams").field("uBitsPositioning"));
        const auto parent = parent_.find(current);
        if (bits.integer_or("bPositioningInfoOverrideParent", 0) != 0 || parent == parent_.end()) {
            return 1;
        }
        current = parent->second;
    }
}

std::optional<ObjectRef> ProjectBuilder::attenuation_ref(std::int64_t id) const {
    const auto it = attenuation_ids_.find(id);
    return it == attenuation_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::state_ref(std::int64_t group, std::int64_t value) const {
    const auto it = state_ids_.find({group, value});
    return it == state_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::switch_ref(std::int64_t group, std::int64_t value) const {
    const auto it = switch_ids_.find({group, value});
    return it == switch_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::group_ref(std::int64_t id, bool states) const {
    const auto& ids = states ? state_group_ids_ : switch_group_ids_;
    const auto it = ids.find(id);
    return it == ids.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::game_param_ref(std::int64_t id) const {
    const auto it = game_param_ids_.find(id);
    return it == game_param_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::trigger_ref(std::int64_t id) const {
    const auto it = trigger_ids_.find(id);
    return it == trigger_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

std::optional<ObjectRef> ProjectBuilder::conversion_ref(std::int64_t codec) const {
    const auto it = conversion_ids_.find(codec);
    return it == conversion_ids_.end() ? std::nullopt : std::optional(it->second.ref());
}

// <SwitchOnRTPC> of a switch group: the game parameter and a curve whose Y
// is the number of the switch among the group's children, from 1; 0 is none.
void ProjectBuilder::apply_switch_on_parameter(const SyncGroup& group, ProjectObject& out) {
    const SwitchOnParameter& on_parameter = *group.on_parameter;
    if (on_parameter.source != RtpcSource::GameParameter) {
        note(Text::ExportSwitchModulator);
        return;
    }
    const std::optional<ObjectRef> control = game_param_ref(on_parameter.control_id);
    if (!control) {
        note(Text::ExportSwitchUnknownParameter);
        return;
    }
    Curve curve;
    for (const SwitchPoint& point : on_parameter.points) {
        const auto found = std::ranges::find(group.values, point.switch_id);
        const double y = found == group.values.end() ? 0 : static_cast<double>(found - group.values.begin() + 1);
        curve.points.push_back({point.x, y, point.shape});
    }
    out.set("UseGameParameter", PropType::Bool, true);
    XmlElement& section = out.section("SwitchOnRTPC");
    section.add(object_ref(*control, "GameParameterRef"));
    section.add(curve_xml(curve, "", curve_flags(CurveScaling::None, false),
                          Guid::from_key(std::format("switch-curve:{}", group.id))));
}

// ------------------------------------------------------------------ busses

void ProjectBuilder::build_busses() {
    WorkUnit& unit = work_unit(busses_category(options_.version), kDefault);
    std::vector<std::int64_t> roots;
    for (const wwiser::Object* bus : busses_) {
        const std::int64_t parent = initial_values(*bus).integer_or("OverrideBusId", 0);
        if (parent == 0 || !busses_ids_.contains(parent)) {
            unit.objects.push_back(bus_object(*bus, 0));
            roots.push_back(id_of(*bus));
        }
    }
    if (unit.objects.empty()) {
        // Without Init.bnk: the master bus every project has, with the
        // busses the banks use as its children.
        ProjectObject master("Bus", master_bus_->name, master_bus_->id);
        master.reference("AudioDevice", system_device_->ref());
        for (const std::int64_t id : missing_busses_) {
            const Identity& identity = busses_ids_.at(id);
            master.add_child(ProjectObject("Bus", identity.name, identity.id));
        }
        unit.objects.push_back(std::move(master));
        note(Text::ExportInitNotOpen);
    } else if (!missing_busses_.empty()) {
        ProjectObject& master = unit.objects.front();
        for (const std::int64_t id : missing_busses_) {
            const Identity& identity = busses_ids_.at(id);
            master.add_child(ProjectObject("Bus", identity.name, identity.id));
        }
        note(Text::ExportMissingBusses);
    }
    if (options_.use_object_paths && !roots.empty()) {
        auto objects = std::exchange(unit.objects, {});
        for (std::size_t i = 0; i < roots.size(); ++i) {
            add_report_object(unit, roots[i], std::move(objects[i]));
        }
    }
}

ProjectObject ProjectBuilder::bus_object(const wwiser::Object& bus, int depth) {
    const std::int64_t id = id_of(bus);
    const Identity& identity = busses_ids_.at(id);
    const bool aux = bus.name() == "CAkAuxBus";
    ProjectObject out(aux ? "AuxBus" : "Bus", identity.name, identity.id);
    const NodeView initial = initial_values(bus);
    apply_bus_settings(initial, out);
    apply_effects(initial.object("BusInitialFxParams"), out, &identity);
    apply_rtpcs(initial.object("InitialRTPC"), out);
    apply_states(initial.object("StateChunk"), out);
    apply_ducks(initial, out);
    if (!aux && initial.integer_or("OverrideBusId", 0) == 0) {
        const auto device = device_ids_.find(initial.integer_or("idDeviceShareset", 0));
        out.reference("AudioDevice", device != device_ids_.end() ? device->second.ref() : system_device_->ref());
    }
    ++report_.busses;

    for (const wwiser::Object* child : busses_) {
        if (initial_values(*child).integer_or("OverrideBusId", 0) == id && id_of(*child) != id && depth < 64) {
            out.add_child(bus_object(*child, depth + 1));
        }
    }
    return out;
}

void ProjectBuilder::apply_bus_settings(const NodeView& initial, ProjectObject& out) {
    const bool aux = out.type() == "AuxBus";
    const NodeView params = initial.object("BusInitialParams");
    apply_props(params, out, PropOwner::Bus, false);

    const NodeView limits(params.field("byBitVector", 0));
    if (limits.integer_or("bKillNewest", 0) != 0) {
        out.set("MaxReachedBehavior", PropType::Int16, std::int64_t{1});
    }
    if (limits.integer_or("bUseVirtualBehavior", 0) != 0) {
        out.set("OverLimitBehavior", PropType::Int16, std::int64_t{1});
    }
    if (limits.integer_or("bIsMaxNumInstIgnoreParent", 0) != 0) {
        out.set("IgnoreParentMaxSoundInstance", PropType::Bool, true);
    }
    if (!aux && limits.integer_or("bIsBackgroundMusic", 0) != 0) {
        out.set("UsedForBackgroundMusic", PropType::Bool, true);
    }
    if (const auto instances = params.integer_or("u16MaxNumInstance", 0); !aux && instances > 0) {
        out.set("UseMaxSoundPerInstance", PropType::Bool, true, true);
        out.set("MaxSoundPerInstance", PropType::Int16, instances, true);
    }
    if (const auto channels = params.integer_or("uChannelConfig", 0); channels != 0) {
        out.set("BusChannelConfig", PropType::Int32, channels, true);
    }
    const NodeView hdr(params.field("byBitVector", 1));
    if (!aux && hdr.integer_or("bIsHdrBus", 0) != 0) {
        out.set("HdrEnable", PropType::Bool, true, true);
    }
    if (!aux && hdr.integer_or("bHdrReleaseModeExponential", 1) == 0) {
        out.set("HdrReleaseTimeMode", PropType::Int16, std::int64_t{0}, true);
    }

    const NodeView positioning = params.object("PositioningParams");
    const NodeView bits(positioning.field("uBitsPositioning"));
    if (bits.integer_or("bHasListenerRelativeRouting", 0) != 0) {
        out.set("ListenerRelativeRouting", PropType::Bool, true);
        const NodeView bits_3d(positioning.field("uBits3d"));
        if (const auto mode = bits_3d.integer_or("eSpatializationMode", 0); mode != 0) {
            out.set("3DSpatialization", PropType::Int16, mode);
        }
    }
    const NodeView aux_params = params.object("AuxParams");
    if (aux_params.flag("byBitVector", 1)) {
        out.set("UseGameAuxSends", PropType::Bool, true);
    }
    const std::vector<std::int64_t> sends = aux_params.integers("auxID");
    for (std::size_t i = 0; i < sends.size(); ++i) {
        if (const auto ref = sends[i] != 0 ? bus_ref(sends[i]) : std::nullopt) {
            out.reference(std::format("UserAuxSend{}", i), *ref);
        }
    }

    if (!aux) {
        if (const double recovery = initial.number_or("RecoveryTime", 1000) / 1000.0; recovery != 1) {
            out.set("RecoveryTime", PropType::Real64, recovery);
        }
        if (const double duck = initial.number_or("fMaxDuckVolume", -96); duck != -96) {
            out.set("MaxDuckVolume", PropType::Real64, duck);
        }
    }
}

// ------------------------------------------------------------------ attenuations

void ProjectBuilder::build_attenuations() {
    WorkUnit& unit = work_unit(kAttenuations, kDefault);
    for (const wwiser::Object* attenuation : attenuations_) {
        const std::int64_t id = id_of(*attenuation);
        const Identity& identity = attenuation_ids_.at(id);
        ProjectObject out("Attenuation", identity.name, identity.id, static_cast<std::uint32_t>(id));
        const NodeView initial = initial_values(*attenuation);
        const bool modern = has_modern_schema(options_.version);
        const bool with_dual_shelf = has_unified_schema(options_.version);
        const bool extended = attenuation->root().version() > 141;
        if (modern && extended && initial.integer_or("bIsHeightSpreadEnabled", 0) != 0) {
            out.set("HeightSpreadEnable", PropType::Bool, true);
        }

        if ((initial.integer_or("bIsConeEnabled", 0) & 1) != 0) {
            const NodeView cone = initial.object("ConeParams");
            out.set("ConeUse", PropType::Bool, true, true);
            out.set("ConeInnerAngle", PropType::Int32, std::llround(cone.number_or("fInsideDegrees", 90)));
            out.set("ConeOuterAngle", PropType::Int32, std::llround(cone.number_or("fOutsideDegrees", 245)));
            out.set("ConeAttenuation", PropType::Real64, cone.number_or("fOutsideVolume", -6), true);
            out.set("ConeLowPassFilterValue", PropType::Int32, std::llround(cone.number_or("LoPass", 0)), true);
            out.set("ConeHighPassFilterValue", PropType::Int32, std::llround(cone.number_or("HiPass", 0)), true);
        }

        const std::vector<NodeView> curves = initial.list("curves").items();
        const double radius = attenuation_radius(initial);
        if (radius > 0 && radius != 100) {
            out.set("RadiusMax", PropType::Real64, radius);
        }

        XmlElement& usages = out.section("CurveUsageInfoList");
        const std::int64_t dry = initial.integer_or("curveToUse[0]", -1);
        const auto slot_list = with_dual_shelf ? std::span<const CurveSlot>(kDualShelfCurveSlots)
                                               : std::span<const CurveSlot>(kCurveSlots);
        const std::size_t distance_slots = with_dual_shelf ? kDualShelfDistanceSlots : kDistanceCurveSlots;
        const std::size_t slots = modern ? slot_list.size() : kDistanceCurveSlots;
        for (std::size_t slot = 0; slot < slots; ++slot) {
            const CurveSlot& info = slot_list[slot];
            const bool environmental = slot >= distance_slots;
            const auto index = environmental && !extended ? -2 : curve_index(initial, slot, with_dual_shelf);
            XmlElement& usage = usages.add(std::string(info.usage)).add("CurveUsageInfo");
            usage.attr("Platform", "Linked");
            if (environmental && index == -2) {
                usage.attr("CurveToUse", "UseProject");
            } else if (index < 0 || index >= static_cast<std::int64_t>(curves.size())) {
                usage.attr("CurveToUse", "None");
            } else if (info.can_use_dry && index == dry) {
                usage.attr("CurveToUse", "UseVolumeDry");
            } else {
                usage.attr("CurveToUse", "Custom");
                const Guid curve_id = Guid::from_key(std::format("attenuation:{}:curve:{}", id, slot));
                usage.add(curve_xml(read_curve(curves[static_cast<std::size_t>(index)]), info.name, info.flags, curve_id));
            }
        }
        add_report_object(unit, id, std::move(out));
        ++report_.attenuations;
    }
}

void ProjectBuilder::build_acoustic_textures() {
    std::unordered_set<std::int64_t> seen;
    for (const wwiser::Root* bank : workspace_.roots()) {
        if (bank->version() <= 122) {
            continue;  // Earlier textures store EQ bands instead of absorption coefficients.
        }
        const auto settings = NodeView(bank).object("GlobalSettingsChunk");
        for (const NodeView& texture : settings.list("acousticTextures").items()) {
            const auto id = texture.integer_or("ID", 0);
            if (!seen.insert(id).second) {
                continue;
            }
            const auto index = static_cast<std::uint16_t>(seen.size() - 1);
            ProjectObject out("AcousticTexture", hashed_name(id),
                              Guid::ranked(std::format("acoustic-texture:{}", id), index));
            for (const auto name : {"AbsorptionOffset", "AbsorptionLow", "AbsorptionMidLow", "AbsorptionMidHigh",
                                    "AbsorptionHigh", "Scattering"}) {
                const double value = texture.number_or(std::format("f{}", name), 0);
                out.set(name, PropType::Real32, value);
            }
            work_unit(kVirtualAcoustics, kDefault).objects.push_back(std::move(out));
        }
    }
}

// ------------------------------------------------------------------ game syncs

void ProjectBuilder::build_game_syncs() {
    work_unit(kStates, kDefault);
    for (const auto& [id, group] : state_groups_) {
        const Identity& identity = state_group_ids_.at(id);
        ProjectObject out("StateGroup", identity.name, identity.id);
        if (group.default_transition && *group.default_transition != 1) {
            out.set("DefaultTransitionTime", PropType::Real64, *group.default_transition);
        }
        const Identity& none = state_ids_.at({id, kNoneState});
        out.add_child(ProjectObject("State", none.name, none.id));
        for (const std::int64_t value : group.values) {
            if (value != kNoneState) {
                const Identity& state = state_ids_.at({id, value});
                out.add_child(ProjectObject("State", state.name, state.id));
            }
        }
        XmlElement* list = nullptr;
        for (const SyncGroup::Transition& transition : group.transitions) {
            const auto from = state_ref(id, transition.from);
            const auto to = state_ref(id, transition.to);
            if (!from || !to) {
                continue;
            }
            if (!list) {
                list = &out.section("TransitionList");
            }
            XmlElement& item = list->add("Transition");
            item.add(object_ref({from->name, from->id, std::nullopt}, "StartState"));
            item.add(object_ref({to->name, to->id, std::nullopt}, "EndState"));
            item.add("Time").text(real_text(transition.seconds));
            item.add("IsShared").text("false");
        }
        auto& unit = report_work_unit(kStates, kDefault, id, identity.name);
        add_report_object(unit, id, std::move(out));
        ++report_.state_groups;
    }

    work_unit(kSwitches, kDefault);
    for (const auto& [id, group] : switch_groups_) {
        const Identity& identity = switch_group_ids_.at(id);
        ProjectObject out("SwitchGroup", identity.name, identity.id);
        for (const std::int64_t value : group.values) {
            const Identity& item = switch_ids_.at({id, value});
            out.add_child(ProjectObject("Switch", item.name, item.id));
        }
        if (group.on_parameter) {
            apply_switch_on_parameter(group, out);
        }
        auto& unit = report_work_unit(kSwitches, kDefault, id, identity.name);
        add_report_object(unit, id, std::move(out));
        ++report_.switch_groups;
    }

    work_unit(kTriggers, kDefault);
    for (const std::int64_t id : triggers_) {
        if (const auto it = trigger_ids_.find(id); it != trigger_ids_.end()) {
            auto& unit = report_work_unit(kTriggers, kDefault, id, it->second.name);
            add_report_object(unit, id, ProjectObject("Trigger", it->second.name, it->second.id));
            ++report_.triggers;
        }
    }

    work_unit(kGameParameters, kDefault);
    for (const auto& [id, param] : game_params_) {
        const Identity& identity = game_param_ids_.at(id);
        ProjectObject out("GameParameter", identity.name, identity.id);
        double min = param.has_range ? param.min : 0;
        double max = param.has_range ? param.max : 100;
        if (param.initial) {
            min = std::min(min, *param.initial);
            max = std::max(max, *param.initial);
        }
        if (max <= min) {
            max = min + 1;
        }
        const double initial = param.initial.value_or(std::clamp(50.0, min, max));
        if (min != 0) {
            out.set("Min", PropType::Real64, min);
        }
        if (max != 100) {
            out.set("Max", PropType::Real64, max);
        }
        if (initial != 50) {
            out.set("InitialValue", PropType::Real64, initial);
        }
        if (param.ramp != 0) {
            out.set("RTPCRamping", PropType::Int16, param.ramp);
            const bool slew = param.ramp == 1;
            const double fallback = slew ? 50 : 0;
            if (param.ramp_up != fallback) {
                out.set(slew ? "SlewRateUp" : "FilterTimeUp", PropType::Real64, param.ramp_up);
            }
            if (param.ramp_down != fallback) {
                out.set(slew ? "SlewRateDown" : "FilterTimeDown", PropType::Real64, param.ramp_down);
            }
        }
        if (param.builtin != 0) {
            out.set("BindToBuiltInParam", PropType::Int16, param.builtin);
        }
        auto& unit = report_work_unit(kGameParameters, kDefault, id, identity.name);
        add_report_object(unit, id, std::move(out));
        ++report_.game_parameters;
    }
}

// ------------------------------------------------------------------ settings

void ProjectBuilder::build_conversions() {
    WorkUnit& unit = work_unit(kConversions, kDefault);
    for (const auto& [codec, identity] : conversion_ids_) {
        ProjectObject out("Conversion", identity.name, identity.id);
        XmlElement& plugin = out.section("ConversionPluginInfoList").add("ConversionPluginInfo").add("ConversionPlugin");
        plugin.attr("Name", "")
            .attr("ID", Guid::from_key(std::format("conversion:{}:plugin", codec)).text())
            .attr("PluginName", std::string(codec_plugin(codec)))
            .attr("CompanyID", "0")
            .attr("PluginID", std::to_string(codec));
        if (codec == 4 && options_.vorbis_quality != 4) {
            plugin.add("PropertyList")
                .add(property_xml({"QualityFactor", PropType::Real32, static_cast<double>(options_.vorbis_quality)}));
        }
        unit.objects.push_back(std::move(out));
    }
}

void ProjectBuilder::build_audio_devices() {
    WorkUnit& unit = work_unit(devices_category(options_.version), kDefault);
    auto add = [&](const Identity& identity, std::int64_t plugin) {
        ProjectObject device("AudioDevice", identity.name, identity.id);
        device.attr("PluginName", std::string(device_plugin(plugin)));
        device.attr("CompanyID", "0");
        device.attr("PluginID", std::to_string(plugin));
        device.attr("PluginType", "7");
        unit.objects.push_back(std::move(device));
    };
    bool has_system = false;
    bool has_none = false;
    for (const wwiser::Object* device : devices_) {
        const auto it = device_ids_.find(id_of(*device));
        if (it == device_ids_.end()) {
            continue;
        }
        const std::int64_t plugin = device_fx(*device) >> 16;
        add(it->second, plugin);
        has_system = has_system || it->second.id == system_device_->id;
        has_none = has_none || plugin == 181;
    }
    if (!has_system) {
        add(*system_device_, 174);
    }
    if (!has_none && (devices_.empty() || has_modern_schema(options_.version))) {
        add({"No_Output", Guid::from_key("device:no_output"), unit.id}, 181);
    }
}

}  // namespace wq::project
