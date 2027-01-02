#include "project/project_schema.h"

#include "project/project_object.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <iterator>
#include <map>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wq::project {
namespace {

auto find_child(XmlElement& parent, std::string_view tag) {
    return std::ranges::find(parent.children(), tag, &XmlElement::name);
}

XmlElement& references(XmlElement& object) {
    const auto list = find_child(object, "ReferenceList");
    if (list != object.children().end()) {
        return *list;
    }
    const auto properties = find_child(object, "PropertyList");
    const auto at = properties == object.children().end() ? object.children().begin() : std::next(properties);
    return *object.children().emplace(at, "ReferenceList");
}

XmlElement& object_list(XmlElement& object, std::string_view name) {
    auto lists = find_child(object, "ObjectLists");
    if (lists == object.children().end()) {
        // Schemas 103 and 119 declare the sections after ObjectLists separately for each object type.
        constexpr std::array<std::string_view, 13> later_sections{
            "ActiveSourceList", "ArgumentList",   "BlendTrackAssocList", "BlendTrackList", "CurveUsageInfoList",
            "DuckingList",      "EntryList",      "ExclusionList",       "GroupingInfo",   "LinkEventRef",
            "Playlist",         "PluginData",     "PluginInnerObjectList",
        };
        const auto following = std::ranges::find_if(object.children(), [&](const XmlElement& child) {
            const std::string_view tag = child.name();
            return std::ranges::any_of(later_sections, [tag](std::string_view section) { return section == tag; }) ||
                   (object.name() == "SourcePlugin" && tag == "Language") ||
                   (object.name() == "MusicTrackSequence" && tag == "ReferenceList");
        });
        lists = object.children().emplace(following, "ObjectLists");
    }
    const auto following = std::ranges::find_if(
        lists->children(), [name](const XmlElement& child) { return child.attribute("Name") > name; });
    return lists->children().emplace(following, "ObjectList")->attr("Name", std::string(name));
}

void add_local(XmlElement& list, XmlElement object) {
    list.add("Reference").add("Local").add(std::move(object));
}

void add_work_unit(XmlElement& ref, std::string_view work_unit_id) {
    if (ref.attribute("WorkUnitID").empty()) {
        ref.attr("WorkUnitID", std::string(work_unit_id));
    }
}

void write_rtpcs(XmlElement& object) {
    const auto properties = find_child(object, "PropertyList");
    if (properties == object.children().end()) {
        return;
    }
    XmlElement* output = nullptr;
    for (auto property = properties->children().begin(); property != properties->children().end();) {
        const auto rtpcs = find_child(*property, "RTPCList");
        if (rtpcs == property->children().end()) {
            ++property;
            continue;
        }
        if (output == nullptr) {
            output = &object_list(object, "RTPC");
        }
        for (XmlElement& rtpc : rtpcs->children()) {
            XmlElement parameter =
                property_xml({"PropertyName", PropType::String, std::string(property->attribute("Name"))});
            rtpc.children().emplace_front("PropertyList").add(std::move(parameter));
            const auto curve = find_child(rtpc, "Curve");
            if (curve != rtpc.children().end()) {
                references(rtpc).add("Reference").attr("Name", "Curve").add("Custom").add(std::move(*curve));
                rtpc.children().erase(curve);
            }
            add_local(*output, std::move(rtpc));
        }
        property->children().erase(rtpcs);
        if (!property->has_children() && property->attribute("Value").empty()) {
            property = properties->children().erase(property);
        } else {
            ++property;
        }
    }
    if (!properties->has_children()) {
        object.children().erase(properties);
    }
}

struct Slot {
    std::optional<XmlElement> effect;
    std::optional<XmlElement> states;
    std::optional<XmlElement> bypass_rtpcs;
    bool bypass = false;
    bool render = false;

    bool empty() const noexcept { return !effect && !states && !bypass_rtpcs && !bypass && !render; }
};

using LocalIds = std::unordered_map<std::string, std::string>;

void collect_local_ids(const XmlElement& element, std::string_view owner, LocalIds& ids) {
    const auto id = element.attribute("ID");
    if (!element.name().ends_with("Ref") && Guid::parse(id)) {
        ids.try_emplace(std::string(id), Guid::from_key(std::format("{}:{}", owner, id)).text());
    }
    for (const auto& child : element.children()) {
        // Meter stores its external Game Parameter reference inside PluginData.
        if (element.name() != "PluginData" || child.name() != "GameParameter") {
            collect_local_ids(child, owner, ids);
        }
    }
}

void replace_local_ids(XmlElement& element, const LocalIds& ids) {
    if (const auto id = element.attribute("ID"); !id.empty()) {
        if (const auto found = ids.find(std::string(id)); found != ids.end()) {
            element.replace_attribute("ID", found->second);
        }
    }
    for (auto& child : element.children()) {
        replace_local_ids(child, ids);
    }
}

std::optional<std::size_t> effect_slot_index(std::string_view name, std::string_view prefix) {
    if (!name.starts_with(prefix)) {
        return std::nullopt;
    }
    name.remove_prefix(prefix.size());
    std::size_t index = 0;
    const auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), index);
    if (error != std::errc{} || end != name.data() + name.size() || index >= 255) {
        return std::nullopt;
    }
    return index;
}

bool is_slot_bypass_name(std::string_view name) {
    return effect_slot_index(name, "BypassEffect").has_value();
}

bool property_is_true(const XmlElement& property) noexcept {
    if (property.attribute("Value") == "True") {
        return true;
    }
    const auto values = std::ranges::find(property.children(), "ValueList", &XmlElement::name);
    if (values == property.children().end()) {
        return false;
    }
    return std::ranges::any_of(
        values->children(), [](const XmlElement& entry) { return entry.name() == "Value" && entry.text() == "True"; });
}

void move_slot_states(XmlElement& object, std::map<std::size_t, Slot>& slots) {
    const auto info = find_child(object, "StateInfo");
    if (info == object.children().end()) {
        return;
    }
    const auto states = find_child(*info, "CustomStateList");
    if (states != info->children().end()) {
        for (auto assignment = states->children().begin(); assignment != states->children().end();) {
            const auto ref = find_child(*assignment, "StateRef");
            const auto state = find_child(*assignment, "CustomState");
            if (ref == assignment->children().end() || state == assignment->children().end()) {
                ++assignment;
                continue;
            }
            const auto props = find_child(*state, "PropertyList");
            if (props == state->children().end()) {
                ++assignment;
                continue;
            }
            bool moved_any = false;
            auto& properties = props->children();
            for (auto property = properties.begin(); property != properties.end();) {
                const auto index = effect_slot_index(property->attribute("Name"), "BypassEffect");
                if (!index) {
                    ++property;
                    continue;
                }
                auto& slot = slots[*index];
                if (!slot.states) {
                    slot.states.emplace("StateInfo");
                    slot.states->add("StatePropertyList").add("Property").attr("Name", "Bypass");
                    slot.states->add("CustomStateList");
                }
                const auto key = std::format("slot-state:{}:{}", state->attribute("ID"), property->attribute("Name"));
                property->replace_attribute("Name", "Bypass");
                auto& target = slot.states->children().back().add("CustomState");
                target.add(*ref);
                target.add("CustomState")
                    .attr("Name", "")
                    .attr("ID", Guid::from_key(key).text())
                    .add("PropertyList")
                    .add(std::move(*property));
                property = properties.erase(property);
                moved_any = true;
            }
            if (moved_any && !props->has_children()) {
                state->children().erase(props);
                if (!state->has_children()) {
                    assignment = states->children().erase(assignment);
                    continue;
                }
            }
            ++assignment;
        }
        if (!states->has_children()) {
            info->children().erase(states);
        }
    }
    if (const auto prop_list = find_child(*info, "StatePropertyList"); prop_list != info->children().end()) {
        prop_list->children().remove_if(
            [](const XmlElement& entry) { return is_slot_bypass_name(entry.attribute("Name")); });
        if (!prop_list->has_children()) {
            info->children().erase(prop_list);
        }
    }
    if (find_child(*info, "CustomStateList") == info->children().end() &&
        find_child(*info, "StatePropertyList") == info->children().end() &&
        find_child(*info, "StateGroupList") == info->children().end()) {
        object.children().erase(info);
    }
}

void write_effects(XmlElement& object) {
    // Bypass actions have their own slot properties and no effect chain.
    if (object.name() == "Action" || object.name() == "CustomState") {
        return;
    }
    std::map<std::size_t, Slot> slots;
    const auto refs = find_child(object, "ReferenceList");
    if (refs != object.children().end()) {
        auto& entries = refs->children();
        for (auto ref = entries.begin(); ref != entries.end();) {
            const auto index = ref->has_children() ? effect_slot_index(ref->attribute("Name"), "Effect") : std::nullopt;
            if (index) {
                slots[*index].effect = std::move(ref->children().front());
                ref = entries.erase(ref);
            } else {
                ++ref;
            }
        }
        if (!refs->has_children()) {
            object.children().erase(refs);
        }
    }
    const auto props = find_child(object, "PropertyList");
    if (props != object.children().end()) {
        auto& properties = props->children();
        for (auto property = properties.begin(); property != properties.end();) {
            const auto name = property->attribute("Name");
            if (const auto index = effect_slot_index(name, "BypassEffect")) {
                const bool bypass_on = property_is_true(*property);
                const auto rtpcs = find_child(*property, "RTPCList");
                if (bypass_on || rtpcs != property->children().end()) {
                    auto& slot = slots[*index];
                    if (bypass_on) {
                        slot.bypass = true;
                    }
                    if (rtpcs != property->children().end()) {
                        if (slot.bypass_rtpcs) {
                            for (auto& rtpc : rtpcs->children()) {
                                slot.bypass_rtpcs->add(std::move(rtpc));
                            }
                        } else {
                            slot.bypass_rtpcs = std::move(*rtpcs);
                        }
                    }
                }
                property = properties.erase(property);
                continue;
            }
            if (const auto index = effect_slot_index(name, "RenderEffect")) {
                if (property_is_true(*property)) {
                    slots[*index].render = true;
                }
                property = properties.erase(property);
                continue;
            }
            ++property;
        }
        if (!props->has_children()) {
            object.children().erase(props);
        }
    }
    move_slot_states(object, slots);
    if (slots.empty()) {
        return;
    }
    std::optional<std::size_t> max_slot;
    for (const auto& [i, slot] : slots) {
        if (!slot.empty()) {
            max_slot = i;
        }
    }
    if (!max_slot) {
        return;
    }
    auto& list = object_list(object, "Effects");
    for (std::size_t i = 0; i <= *max_slot; ++i) {
        XmlElement item("EffectSlot");
        item.attr("Name", "")
            .attr("ID", Guid::from_key(std::format("effect-slot:{}:{}", object.attribute("ID"), i)).text());
        if (const auto it = slots.find(i); it != slots.end() && !it->second.empty()) {
            auto& slot = it->second;
            if (slot.bypass || slot.render || slot.bypass_rtpcs) {
                auto& property_list = item.add("PropertyList");
                if (slot.bypass || slot.bypass_rtpcs) {
                    XmlElement bypass("Property");
                    bypass.attr("Name", "Bypass").attr("Type", "bool");
                    if (slot.bypass) {
                        bypass.attr("Value", "True");
                    }
                    if (slot.bypass_rtpcs) {
                        bypass.add(std::move(*slot.bypass_rtpcs));
                    }
                    property_list.add(std::move(bypass));
                }
                if (slot.render) {
                    property_list.add(property_xml({"Render", PropType::Bool, true}));
                }
            }
            if (slot.effect) {
                if (slot.effect->name() == "Custom") {
                    LocalIds ids;
                    collect_local_ids(*slot.effect, item.attribute("ID"), ids);
                    replace_local_ids(*slot.effect, ids);
                }
                references(item).add("Reference").attr("Name", "Effect").add(std::move(*slot.effect));
            }
            if (slot.states) {
                item.add(std::move(*slot.states));
            }
        }
        add_local(list, std::move(item));
    }
}

void write_playlist(XmlElement& object, std::string_view work_unit_id) {
    auto playlist = find_child(object, "Playlist");
    if (playlist == object.children().end()) {
        return;
    }
    if (object.name() == "MusicPlaylistContainer") {
        if (playlist->has_children()) {
            references(object)
                .add("Reference")
                .attr("Name", "PlaylistRoot")
                .add("Custom")
                .add(std::move(playlist->children().front()));
        }
    } else {
        auto& list = object_list(object, "Playlist");
        for (auto& item : playlist->children()) {
            item.rename("ObjectRef");
            add_work_unit(item, work_unit_id);
            list.add("Reference").add(std::move(item));
        }
    }
    object.children().erase(playlist);
}

void write_music(XmlElement& object) {
    const auto transitions = find_child(object, "TransitionList");
    if (transitions != object.children().end() && object.name() != "StateGroup") {
        if (transitions->has_children()) {
            auto& root = transitions->children().front();
            if (object.name() != "MusicTrack" && find_child(root, "ChildrenList") == root.children().end()) {
                XmlElement rule("MusicTransition");
                rule.attr("Name", "Transition")
                    .attr("ID", Guid::from_key(std::format("default-transition:{}", root.attribute("ID"))).text());
                rule.add("TransitionInfo");
                root.children().emplace(find_child(root, "TransitionInfo"), "ChildrenList")->add(std::move(rule));
            }
            references(object).add("Reference").attr("Name", "TransitionRoot").add("Custom").add(std::move(root));
        }
        object.children().erase(transitions);
    }
    for (const auto& [tag, name] :
         {std::pair{"SequenceList", "Sequences"}, {"ClipList", "Clips"}, {"CueList", "Cues"}}) {
        const auto old = find_child(object, tag);
        if (old == object.children().end()) {
            continue;
        }
        auto& list = object_list(object, name);
        for (auto& item : old->children()) {
            add_local(list, std::move(item));
        }
        object.children().erase(old);
    }
}

void move_music_object_lists(XmlElement& object) {
    for (const auto& [tag, name] :
         {std::pair{"SequenceList", "Sequences"}, {"ClipList", "Clips"}, {"CueList", "Cues"},
          {"StingerList", "Stingers"}}) {
        const auto old = find_child(object, tag);
        if (old == object.children().end()) {
            continue;
        }
        auto& list = object_list(object, name);
        for (auto& item : old->children()) {
            add_local(list, std::move(item));
        }
        object.children().erase(old);
    }
}

struct SlotPlugin {
    std::string_view name;
    std::string_view plugin_id;
    std::string_view ref_name;
};

std::optional<SlotPlugin> slot_plugin_for(std::string_view owner_type, std::string_view list_name) {
    if (list_name == "Playlist") {
        return SlotPlugin{"PlaylistSlot", "86", "PlaylistObject"};
    }
    if (list_name == "Arguments") {
        return owner_type == "DialogueEvent" ? SlotPlugin{"ArgumentsSlot", "87", "Argument"}
                                             : SlotPlugin{"MusicArgumentsSlot", "89", "Argument"};
    }
    if (list_name == "EntryPath") {
        return SlotPlugin{"EntryPathSlot", "88", "EntryPathObject"};
    }
    return std::nullopt;
}

void unwrap_unified_object_lists(XmlElement& object) {
    const auto lists = find_child(object, "ObjectLists");
    if (lists == object.children().end()) {
        return;
    }
    for (XmlElement& list : lists->children()) {
        const auto list_name = list.attribute("Name");
        const auto slot_info = slot_plugin_for(object.name(), list_name);
        std::list<XmlElement> converted;
        std::size_t index = 0;
        for (XmlElement& entry : list.children()) {
            if (entry.name() != "Reference" || entry.children().empty()) {
                converted.push_back(std::move(entry));
                ++index;
                continue;
            }
            XmlElement& payload = entry.children().front();
            if (payload.name() == "Local" && !payload.children().empty()) {
                converted.push_back(std::move(payload.children().front()));
            } else if (payload.name() == "ObjectRef" && slot_info) {
                XmlElement slot("PluginInnerObject");
                slot.attr("Name", "")
                    .attr("ID", Guid::from_key(std::format("slot:{}:{}:{}", object.attribute("ID"), list_name, index))
                                    .text())
                    .attr("PluginName", std::string(slot_info->name))
                    .attr("CompanyID", "0")
                    .attr("PluginID", std::string(slot_info->plugin_id));
                slot.add("ReferenceList")
                    .add("Reference")
                    .attr("Name", std::string(slot_info->ref_name))
                    .add(std::move(payload));
                converted.push_back(std::move(slot));
            } else {
                converted.push_back(std::move(entry));
            }
            ++index;
        }
        list.children() = std::move(converted);
    }
}

void apply_music_object_lists(XmlElement& object) {
    if (!object.attribute("ID").empty()) {
        move_music_object_lists(object);
    }
    for (auto& child : object.children()) {
        apply_music_object_lists(child);
    }
}

void apply_modern_schema(XmlElement& object, std::string_view work_unit_id) {
    if (!object.attribute("ID").empty()) {
        write_effects(object);
        write_rtpcs(object);
        write_playlist(object, work_unit_id);
        write_music(object);
    }
    for (auto& child : object.children()) {
        if (child.name() == "StateInfo" && object.name() != "EffectSlot") {
            const auto properties = find_child(child, "StatePropertyList");
            if (properties != child.children().end()) {
                // Modern schemas do not infer user auxiliary send volumes from CustomState values.
                const bool has_aux_volume = std::ranges::any_of(properties->children(), [](const XmlElement& entry) {
                    return entry.attribute("Name").starts_with("UserAuxSendVolume");
                });
                if (has_aux_volume) {
                    properties->children().remove_if([](const XmlElement& entry) {
                        const auto name = entry.attribute("Name");
                        return name.starts_with("BypassEffect") && name != "BypassEffect";
                    });
                } else {
                    child.children().erase(properties);
                }
            }
        }
        apply_modern_schema(child, work_unit_id);
    }
}

void apply_unified_object_lists(XmlElement& object) {
    if (!object.attribute("ID").empty()) {
        unwrap_unified_object_lists(object);
    }
    for (auto& child : object.children()) {
        apply_unified_object_lists(child);
    }
}

}  // namespace

void adapt_object_schema(XmlElement& object, std::string_view work_unit_id, ProjectVersion version) {
    if (has_modern_schema(version)) {
        apply_modern_schema(object, work_unit_id);
        if (has_unified_schema(version)) {
            apply_unified_object_lists(object);
        }
    } else if (has_music_object_lists(version)) {
        apply_music_object_lists(object);
    }
}

}  // namespace wq::project
