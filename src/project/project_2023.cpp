#include "project/project_2023.h"

#include "project/project_object.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <iterator>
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
        // Schema 119 declares the sections after ObjectLists separately for each object type.
        constexpr std::array<std::string_view, 10> later_sections{
            "ActiveSourceList", "BlendTrackAssocList", "BlendTrackList", "CurveUsageInfoList", "DuckingList",
            "ExclusionList",    "GroupingInfo",        "LinkEventRef",   "PluginData",         "PluginInnerObjectList",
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
    bool bypass = false;
    bool render = false;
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

Slot* effect_slot(std::vector<Slot>& slots, std::string_view name, std::string_view prefix) {
    if (!name.starts_with(prefix)) {
        return nullptr;
    }
    name.remove_prefix(prefix.size());
    std::size_t index = 0;
    const auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), index);
    if (error != std::errc{} || end != name.data() + name.size() || index >= 255) {
        return nullptr;
    }
    if (index >= slots.size()) {
        slots.resize(index + 1);
    }
    return &slots[index];
}

void move_slot_states(XmlElement& object, std::vector<Slot>& slots) {
    const auto info = find_child(object, "StateInfo");
    if (info == object.children().end()) {
        return;
    }
    const auto states = find_child(*info, "CustomStateList");
    if (states == info->children().end()) {
        return;
    }
    for (auto& assignment : states->children()) {
        const auto ref = find_child(assignment, "StateRef");
        const auto state = find_child(assignment, "CustomState");
        if (ref == assignment.children().end() || state == assignment.children().end()) {
            continue;
        }
        const auto props = find_child(*state, "PropertyList");
        if (props == state->children().end()) {
            continue;
        }
        auto& properties = props->children();
        for (auto property = properties.begin(); property != properties.end();) {
            auto* slot = effect_slot(slots, property->attribute("Name"), "BypassEffect");
            if (!slot) {
                ++property;
                continue;
            }
            if (!slot->states) {
                slot->states.emplace("StateInfo");
                slot->states->add("StatePropertyList").add("Property").attr("Name", "Bypass");
                slot->states->add("CustomStateList");
            }
            const auto key = std::format("slot-state:{}:{}", state->attribute("ID"), property->attribute("Name"));
            property->replace_attribute("Name", "Bypass");
            auto& target = slot->states->children().back().add("CustomState");
            target.add(*ref);
            target.add("CustomState")
                .attr("Name", "")
                .attr("ID", Guid::from_key(key).text())
                .add("PropertyList")
                .add(std::move(*property));
            property = properties.erase(property);
        }
        if (!props->has_children()) {
            state->children().erase(props);
        }
    }
}

void write_effects(XmlElement& object) {
    // Bypass actions have their own slot properties and no effect chain.
    if (object.name() == "Action" || object.name() == "CustomState") {
        return;
    }
    std::vector<Slot> slots;
    const auto refs = find_child(object, "ReferenceList");
    if (refs != object.children().end()) {
        auto& entries = refs->children();
        for (auto ref = entries.begin(); ref != entries.end();) {
            auto* slot = ref->has_children() ? effect_slot(slots, ref->attribute("Name"), "Effect") : nullptr;
            if (slot) {
                slot->effect = std::move(ref->children().front());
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
        props->children().remove_if([&](const XmlElement& property) {
            const auto name = property.attribute("Name");
            if (auto* slot = effect_slot(slots, name, "BypassEffect")) {
                slot->bypass = true;
                return true;
            }
            if (auto* slot = effect_slot(slots, name, "RenderEffect")) {
                slot->render = true;
                return true;
            }
            return false;
        });
        if (!props->has_children()) {
            object.children().erase(props);
        }
    }
    move_slot_states(object, slots);
    if (slots.empty()) {
        return;
    }
    auto& list = object_list(object, "Effects");
    for (std::size_t i = 0; i < slots.size(); ++i) {
        auto& slot = slots[i];
        XmlElement item("EffectSlot");
        item.attr("Name", "")
            .attr("ID", Guid::from_key(std::format("effect-slot:{}:{}", object.attribute("ID"), i)).text());
        if (slot.bypass || slot.render) {
            auto& property_list = item.add("PropertyList");
            if (slot.bypass) {
                property_list.add(property_xml({"Bypass", PropType::Bool, true}));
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
        add_local(list, std::move(item));
    }
}

void write_playlist(XmlElement& object, std::string_view work_unit_id) {
    auto playlist = find_child(object, "Playlist");
    if (playlist == object.children().end()) {
        return;
    }
    if (object.name() == "MusicPlaylistContainer") {
        references(object)
            .add("Reference")
            .attr("Name", "PlaylistRoot")
            .add("Custom")
            .add(std::move(playlist->children().front()));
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
        auto& root = transitions->children().front();
        if (object.name() != "MusicTrack" && find_child(root, "ChildrenList") == root.children().end()) {
            XmlElement rule("MusicTransition");
            rule.attr("Name", "Transition")
                .attr("ID", Guid::from_key(std::format("default-transition:{}", root.attribute("ID"))).text());
            rule.add("TransitionInfo");
            root.children().emplace(find_child(root, "TransitionInfo"), "ChildrenList")->add(std::move(rule));
        }
        references(object).add("Reference").attr("Name", "TransitionRoot").add("Custom").add(std::move(root));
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

}  // namespace

void write_2023_object(XmlElement& object, std::string_view work_unit_id) {
    if (!object.attribute("ID").empty()) {
        write_rtpcs(object);
        write_effects(object);
        write_playlist(object, work_unit_id);
        write_music(object);
    }
    for (auto& child : object.children()) {
        if (child.name() == "StateInfo" && object.name() != "EffectSlot") {
            const auto properties = find_child(child, "StatePropertyList");
            if (properties != child.children().end()) {
                // Wwise 2023 does not infer user auxiliary send volumes from CustomState values.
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
        write_2023_object(child, work_unit_id);
    }
}

}  // namespace wq::project
