#include "core/media_names.h"
#include "core/music.h"
#include "core/strings.h"
#include "project/project_builder.h"

#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>
#include <wwiser/names.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <functional>
#include <ranges>
#include <utility>

namespace wq::project {
namespace {

bool is_audio_type(std::string_view type) {
    return type == "CAkSound" || type == "CAkRanSeqCntr" || type == "CAkSwitchCntr" || type == "CAkLayerCntr" ||
           type == "CAkActorMixer" || is_music_type(type);
}

}  // namespace

bool is_music_type(std::string_view type) {
    return type == "CAkMusicTrack" || type == "CAkMusicSegment" || type == "CAkMusicRanSeqCntr" ||
           type == "CAkMusicSwitchCntr";
}

void SyncGroup::add_value(std::int64_t value) {
    if (value != 0 && std::ranges::find(values, value) == values.end()) {
        values.push_back(value);
    }
}

void GameParam::include(double x) {
    if (!has_range) {
        min = max = x;
        has_range = true;
        return;
    }
    min = std::min(min, x);
    max = std::max(max, x);
}

Guid work_unit_id(const Category& category, std::string_view name) {
    return Guid::from_key(std::format("workunit:{}:{}", category.folder, name));
}

ProjectBuilder::ProjectBuilder(const Workspace& workspace, const MediaReader& media, const ProjectExportOptions& options,
                               ProjectExportReport& report)
    : workspace_(workspace), media_(media), options_(options), report_(report) {}

ProjectModel ProjectBuilder::build() {
    collect();

    assign_mixing_identities();
    assign_effect_identities();
    assign_audio_identities();
    assign_event_identities();

    build_conversions();
    build_audio_devices();
    build_effects();
    build_modulators();
    build_busses();
    build_attenuations();
    build_acoustic_textures();
    build_game_syncs();
    build_actor_mixer();
    build_events();
    build_dialogue_events();
    build_soundbanks();

    for (const auto& [text, count] : notes_) {
        report_.notes.push_back(count > 1 ? std::format("{}: {}", text, count) : text);
    }
    report_.work_units = model_.work_units.size();
    return std::move(model_);
}

// ------------------------------------------------------------------ collect

void ProjectBuilder::collect() {
    // Switch containers first: the authoring tool writes their switch lists in the order
    // of the group's values, which Init.bnk lists in another order (by the
    // game parameter of the switch graph).
    for_each_canonical([this](const wwiser::Object& item) {
        if (item.name() == "CAkSwitchCntr") {
            collect_switch_container(initial_values(item));
        }
    });
    for (const wwiser::Root* bank : workspace_.roots()) {
        collect_global_settings(*bank);
        collect_env_settings(*bank);
    }
    for_each_canonical([this](const wwiser::Object& item) { collect_object(item); });
    collect_named_group_values();
}

void ProjectBuilder::collect_named_group_values() {
    const wwiser::Names* names = workspace_.names();
    if (names == nullptr) {
        return;
    }
    for (auto& [id, group] : state_groups_) {
        for (const std::int64_t value : names->group_values(id, true)) {
            group.add_value(value);
        }
    }
    for (auto& [id, group] : switch_groups_) {
        for (const std::int64_t value : names->group_values(id, false)) {
            group.add_value(value);
        }
    }
}

void ProjectBuilder::for_each_canonical(const std::function<void(const wwiser::Object&)>& visit) const {
    const wwiser::Hierarchy& hierarchy = workspace_.hierarchy();
    for (const wwiser::Root* bank : workspace_.roots()) {
        for (const wwiser::Object* item : wwiser::hirc_items(*bank)) {
            const auto id = wwiser::Hierarchy::id(*item);
            // An object in several banks is exported once, from the first.
            if (id && hierarchy.object(*id) == item) {
                visit(*item);
            }
        }
    }
}

void ProjectBuilder::collect_object(const wwiser::Object& obj) {
    const std::string_view type = obj.name();
    const NodeView initial = initial_values(obj);
    if (is_audio_type(type)) {
        audio_objects_.push_back(&obj);
        audio_ids_.insert(*wwiser::Hierarchy::id(obj));
        const NodeView base = node_base(obj);
        collect_bus_use(base.integer_or("OverrideBusId", 0));
        for (const std::int64_t send : base.object("AuxParams").integers("auxID")) {
            collect_bus_use(send);
        }
        collect_state_chunk(base.object("StateChunk"));
        collect_rtpcs(base.object("InitialRTPC"));
        collect_blend_tracks(initial);
        for (const wwiser::MediaRef& source : wwiser::Hierarchy::sources(obj)) {
            codecs_.insert(source.plugin_id >> 16);
        }
        if (is_music_type(type)) {
            collect_music(type, initial);
        }
        return;
    }
    if (type == "CAkEvent") {
        events_.push_back(&obj);
        return;
    }
    if (type == "CAkDialogueEvent") {
        dialogue_events_.push_back(&obj);
        collect_decision_tree(read_decision_tree(initial));
        return;
    }
    if (type == "CAkBus" || type == "CAkAuxBus") {
        busses_.push_back(&obj);
        collect_state_chunk(initial.object("StateChunk"));
        collect_rtpcs(initial.object("InitialRTPC"));
        return;
    }
    if (type == "CAkAttenuation") {
        const auto environment = NodeView(&obj.root()).object("EnvSettingsChunk").integer_or("attenuationID", -1);
        if (environment > 0 && environment == id_of(obj)) {
            if (model_.obs_occ_curves.empty()) {
                model_.obs_occ_curves = environment_curves(initial);
            }
            return;
        }
        attenuations_.push_back(&obj);
        collect_rtpcs(initial.object("InitialRTPC"));
        return;
    }
    if (type.starts_with("CAkAction")) {
        collect_action(obj);
        return;
    }
    if (type == "CAkState") {
        return;  // values of a state: written in the StateInfo of its owner
    }
    if (type == "CAkAudioDevice") {
        devices_.push_back(&obj);
        return;
    }
    // A source plugin's CAkFxCustom too: written in the SourcePlugin of its sound.
    if (type == "CAkFxCustom" || type == "CAkFxShareSet") {
        collect_effect(obj);
        return;
    }
    if (std::optional<Modulator> modulator = read_modulator(obj)) {
        collect_rtpcs(NodeView(&obj).object("ModulatorInitialValues").object("InitialRTPC"));
        modulators_.push_back(std::move(*modulator));
        return;
    }
    note(Text::ExportObjectsNotCarried, type);
}

void ProjectBuilder::collect_global_settings(const wwiser::Root& bank) {
    const NodeView settings = NodeView(&bank).object("GlobalSettingsChunk");
    if (!settings) {
        return;
    }
    if (!model_.maximum_filter_accumulation) {
        model_.maximum_filter_accumulation = read_maximum_filter_accumulation(settings);
    }
    for (const NodeView& item : settings.list("StateGroups").items()) {
        SyncGroup& group = state_group(item.integer_or("ulStateGroupID", 0));
        group.default_transition = item.number_or("DefaultTransitionTime", 0) / 1000.0;
        // Banks <= v52 have two "mapTransitions" lists: custom states first, then real transitions.
        if (item.node()) {
            for (const wwiser::Node* child : item.node()->children()) {
                if (child->kind() != wwiser::NodeKind::List || child->name() != "mapTransitions") {
                    continue;
                }
                for (const NodeView& transition : NodeView(child).items()) {
                    const auto from = transition.integer("StateFrom");
                    const auto to = transition.integer("StateTo");
                    if (!from || !to) {
                        continue;
                    }
                    group.add_value(*from);
                    group.add_value(*to);
                    group.transitions.push_back({*from, *to, transition.number_or("TransitionTime", 0) / 1000.0});
                }
            }
        }
    }
    for (SwitchOnParameter& on_parameter : read_switch_parameters(settings)) {
        SyncGroup& group = switch_group(on_parameter.group_id);
        // Wwise refuses to load a SwitchOnRTPC curve with an empty PointList.
        if (on_parameter.points.empty()) {
            continue;
        }
        GameParam& param = game_param(on_parameter.control_id);
        for (const SwitchPoint& point : on_parameter.points) {
            group.add_value(point.switch_id);
            param.include(point.x);
        }
        group.on_parameter = std::move(on_parameter);
    }
    for (const NodeView& item : settings.list("pRTPCMgr").items()) {
        GameParam& param = game_param(item.integer_or("RTPC_ID", 0));
        param.initial = item.number_or("fValue", 0);
        param.ramp = item.integer_or("rampType", 0);
        param.ramp_up = item.number_or("fRampUp", 0);
        param.ramp_down = item.number_or("fRampDown", 0);
        param.builtin = item.integer_or("eBindToBuiltInParam", 0);
    }
}

// The obstruction/occlusion curves of the first Init.bnk.
void ProjectBuilder::collect_env_settings(const wwiser::Root& bank) {
    const NodeView settings = NodeView(&bank).object("EnvSettingsChunk");
    if (settings && model_.obs_occ_curves.empty()) {
        model_.obs_occ_curves = read_obs_occ_curves(settings);
    }
}

void ProjectBuilder::collect_state_chunk(const NodeView& chunk) {
    for (const NodeView& item : chunk.list("pStateChunks").items()) {
        SyncGroup& group = state_group(item.integer_or("ulStateGroupID", 0));
        for (const NodeView& state : item.list("pStates").items()) {
            group.add_value(state.integer_or("ulStateID", 0));
        }
    }
}

void ProjectBuilder::collect_rtpcs(const NodeView& initial_rtpc) {
    const std::vector<NodeView> rtpcs = initial_rtpc.list("pRTPCMgr").items();
    for (const NodeView& rtpc : rtpcs) {
        if (rtpc.integer_or("rtpcType", 0) != 0) {
            continue;  // MIDI parameter or modulator
        }
        GameParam& param = game_param(rtpc.integer_or("RTPCID", 0));
        for (const NodeView& point : rtpc.list("pRTPCMgr").items()) {
            param.include(point.number_or("From", 0));
        }
    }
}

// Game parameters of blend tracks: the crossfade and the track RTPCs.
void ProjectBuilder::collect_blend_tracks(const NodeView& initial) {
    for (const NodeView& layer : initial.list("pLayers").items()) {
        const NodeView values = layer.object("LayerInitialValues");
        collect_rtpcs(values.object("InitialRTPC"));
        const std::int64_t control = values.integer_or("rtpcID", 0);
        if (control == 0 || values.integer_or("rtpcType", 0) != 0) {
            continue;
        }
        GameParam& param = game_param(control);
        for (const NodeView& assoc : values.list("assocs").items()) {
            for (const NodeView& point : assoc.list("pRTPCMgr").items()) {
                param.include(point.number_or("From", 0));
            }
        }
    }
}

void ProjectBuilder::collect_switch_container(const NodeView& values) {
    const std::int64_t group_id = values.integer_or("ulGroupID", 0);
    SyncGroup& group = values.integer_or("eGroupType", 0) == 1 ? state_group(group_id) : switch_group(group_id);
    // The authoring tool writes the switch list in the order of the group's values.
    for (const NodeView& package : values.list("SwitchList").items()) {
        group.add_value(package.integer_or("ulSwitchID", 0));
    }
    group.add_value(values.integer_or("ulDefaultSwitch", 0));
}

// Custom cue names, the triggers of stingers and the values of the groups
// that switch tracks and switch containers decide on.
void ProjectBuilder::collect_music(std::string_view type, const NodeView& initial) {
    if (type == "CAkMusicSegment") {
        // Transitions name custom cues by hash; the cue id is that hash.
        for (const MusicCue& cue : read_music_segment(initial).cues) {
            if (!cue.name.empty()) {
                cue_names_.try_emplace(cue.id, cue.name);
            }
        }
    }
    for (const MusicStinger& stinger : read_music_stingers(music_node_params(initial))) {
        triggers_.insert(stinger.trigger_id);
    }
    if (type == "CAkMusicTrack") {
        if (const std::optional<TrackSwitch> switching = read_music_track(initial).switching) {
            SyncGroup& group = switching->state ? state_group(switching->group_id) : switch_group(switching->group_id);
            for (const std::int64_t value : switching->values) {
                group.add_value(value);
            }
            group.add_value(switching->default_value);
        }
    }
    if (type == "CAkMusicSwitchCntr") {
        collect_decision_tree(read_decision_tree(initial));
    }
}

void ProjectBuilder::collect_decision_tree(const DecisionTree& tree) {
    for (const DecisionArgument& argument : tree.arguments) {  // the groups even when every key is "any"
        if (argument.state) {
            state_group(argument.group_id);
        } else {
            switch_group(argument.group_id);
        }
    }
    for (const DecisionPath& path : decision_paths(tree)) {
        for (std::size_t level = 0; level < path.keys.size(); ++level) {
            const DecisionArgument& argument = tree.arguments[level];
            SyncGroup& group = argument.state ? state_group(argument.group_id) : switch_group(argument.group_id);
            group.add_value(path.keys[level]);  // 0 (any value) is not one
        }
    }
}

void ProjectBuilder::collect_action(const wwiser::Object& action) {
    const std::string_view type = action.name();
    const NodeView initial = initial_values(action);
    if (type == "CAkActionTrigger") {
        triggers_.insert(initial.integer_or("idExt", 0));
    } else if (type == "CAkActionSetState") {
        const NodeView params = initial.object("StateActionParams");
        state_group(params.integer_or("ulStateGroupID", 0)).add_value(params.integer_or("ulTargetStateID", 0));
    } else if (type == "CAkActionSetSwitch") {
        const NodeView params = initial.object("SwitchActionParams");
        switch_group(params.integer_or("ulSwitchGroupID", 0)).add_value(params.integer_or("ulSwitchStateID", 0));
    } else if (type == "CAkActionSetGameParameter") {
        game_param(initial.integer_or("idExt", 0));
    }
}

void ProjectBuilder::collect_bus_use(std::int64_t id) {
    if (id != 0 && std::ranges::find(missing_busses_, id) == missing_busses_.end()) {
        missing_busses_.push_back(id);  // filtered by the loaded busses later
    }
}

SyncGroup& ProjectBuilder::state_group(std::int64_t id) {
    SyncGroup& group = state_groups_[id];
    group.id = id;
    return group;
}

SyncGroup& ProjectBuilder::switch_group(std::int64_t id) {
    SyncGroup& group = switch_groups_[id];
    group.id = id;
    return group;
}

GameParam& ProjectBuilder::game_param(std::int64_t id) {
    GameParam& param = game_params_[id];
    param.id = id;
    return param;
}

// ------------------------------------------------------------------ names

std::string ProjectBuilder::hashed_name(std::int64_t id) {
    if (const wwiser::Names* names = workspace_.names()) {
        if (const wwiser::NameRow* row = names->row(id); row && row->hashname) {
            return *row->hashname;
        }
    }
    ++report_.unnamed_hashed;
    if (auto name = hash_names_.find(static_cast<std::uint32_t>(id))) {
        return *name;
    }
    return std::format("_{}", id);
}

std::string ProjectBuilder::object_name(std::int64_t id) const {
    if (const wwiser::Names* names = workspace_.names()) {
        if (const wwiser::NameRow* row = names->row(id)) {
            if (row->hashname) {
                return *row->hashname;
            }
            if (row->guidname) {
                return *row->guidname;
            }
        }
    }
    return std::to_string(id);
}

std::string ProjectBuilder::language_name(const wwiser::Root& bank) const {
    const auto lang = workspace_.bank_language(bank);
    if (lang == 0) {
        return "SFX";
    }
    if (const auto name = workspace_.known_voice_language_name(lang); !name.empty()) {
        return std::string(name);
    }
    return std::format("Language_{}", lang);
}

std::string ProjectBuilder::media_language(const MediaLocation& location) const {
    if (location.file.kind == FileKind::Bank) {
        return language_name(*workspace_.banks()[location.file.index].root);
    }
    if (location.file.kind == FileKind::Package) {
        std::string name = workspace_.language_name(location.file, location.language);
        return name.empty() || lowercase(name) == "sfx" ? "SFX" : name;
    }
    const auto lang = workspace_.copy_language(location);
    if (lang == 0) {
        return "SFX";
    }
    if (const auto name = workspace_.known_voice_language_name(lang); !name.empty()) {
        return std::string(name);
    }
    return std::format("Language_{}", lang);
}

// ------------------------------------------------------------------ helpers

std::string clean_name(std::string_view name) {
    std::string result;
    for (const char c : name) {
        const bool refused = static_cast<unsigned char>(c) < 0x20 || std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos;
        result += refused ? '_' : c;
    }
    const auto first = result.find_first_not_of(' ');
    const auto last = result.find_last_not_of(' ');
    return first == std::string::npos ? std::string("_") : result.substr(first, last - first + 1);
}

std::string NameScope::take(std::string_view name, std::int64_t id) {
    std::string result = clean_name(name);
    for (int attempt = 0;; ++attempt) {
        if (used_.insert(lowercase(result)).second) {
            return result;
        }
        result = attempt == 0 ? std::format("{}_{}", clean_name(name), id)
                              : std::format("{}_{}_{}", clean_name(name), id, attempt);
    }
}

void ProjectBuilder::note(const std::string& text) {
    ++notes_[text];
}

std::vector<std::string_view> ProjectBuilder::report_folders(const Category& category, std::int64_t id,
                                                             std::string_view name) const {
    const auto* names = workspace_.names();
    if (!options_.use_object_paths || !names) {
        return {};
    }
    std::vector<std::string_view> parts;
    auto path = names->object_path(id);
    if (path.starts_with('\\')) {
        path.remove_prefix(1);
        for (const auto part : path | std::views::split('\\')) {
            parts.emplace_back(part.begin(), part.end());
        }
    }
    auto matches_category = [&](std::string_view root) {
        const auto name = lowercase(root);
        if (name == lowercase(category.folder)) {
            return true;
        }
        if (category.folder == kContainers.folder) {
            return name == lowercase(kActorMixer.folder) || name == lowercase(kInteractiveMusic.folder);
        }
        if (category.folder == kActorMixer.folder || category.folder == kInteractiveMusic.folder) {
            return name == lowercase(kContainers.folder);
        }
        if (category.folder == kBusses.folder || category.folder == kMasterMixer.folder) {
            return name == lowercase(kBusses.folder) || name == lowercase(kMasterMixer.folder);
        }
        if (category.folder == kDevices.folder || category.folder == kAudioDevices.folder) {
            return name == lowercase(kDevices.folder) || name == lowercase(kAudioDevices.folder);
        }
        return false;
    };
    if (parts.size() < 3 || !matches_category(parts.front()) || lowercase(parts.back()) != lowercase(name)) {
        return {};
    }
    parts.erase(parts.begin());
    parts.pop_back();
    if (!std::ranges::all_of(parts, [](std::string_view folder) {
            return folder != "." && folder != ".." && clean_name(folder) == folder;
        })) {
        return {};
    }
    return parts;
}

Guid ProjectBuilder::report_work_unit_id(const Category& category, const std::string& fallback, std::int64_t id,
                                         std::string_view name) {
    return options_.use_object_paths ? report_work_unit(category, fallback, id, name).id
                                     : work_unit_id(category, fallback);
}

WorkUnit& ProjectBuilder::report_work_unit(const Category& category, const std::string& fallback, std::int64_t id,
                                           std::string_view name) {
    if (!options_.use_object_paths) {
        return work_unit(category, fallback);
    }
    const auto folders = report_folders(category, id, name);
    auto unit_name =
        !folders.empty() && valid_file_component(folders.front()) ? std::string(folders.front()) : fallback;
    const auto key = lowercase(unit_name);
    if (key == lowercase(kDefaultWorkUnit)) {
        unit_name = kDefaultWorkUnit;
    }
    for (auto& unit : model_.work_units) {
        if (unit.category.folder == category.folder && lowercase(unit.name) == key) {
            return unit;
        }
    }
    return work_unit(category, unit_name);
}

void ProjectBuilder::add_report_object(WorkUnit& unit, std::int64_t id, ProjectObject object) const {
    const auto path = report_folders(unit.category, id, object.name());
    auto folders = std::span(path);
    if (!folders.empty() && lowercase(folders.front()) == lowercase(unit.name)) {
        folders = folders.subspan(1);
    }
    auto* children = &unit.objects;
    std::string key = "report-folder:" + unit.id.text();
    for (const auto name : folders) {
        key += "\\" + lowercase(name);
        const auto folder = std::ranges::find_if(*children, [&](const ProjectObject& child) {
            return child.type() == "Folder" && lowercase(child.name()) == lowercase(name);
        });
        if (folder == children->end()) {
            children = &children->emplace_back("Folder", std::string(name), Guid::from_key(key)).children();
        } else {
            children = &folder->children();
        }
    }
    children->push_back(std::move(object));
}

WorkUnit& ProjectBuilder::work_unit(const Category& category, const std::string& name) {
    for (WorkUnit& unit : model_.work_units) {
        if (unit.category.folder == category.folder && unit.name == name) {
            return unit;
        }
    }
    return model_.work_units.emplace_back(WorkUnit{category, name, work_unit_id(category, name), {}});
}

}  // namespace wq::project
