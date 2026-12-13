#include "project/project_object.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <system_error>
#include <utility>

namespace wq::project {
namespace {

std::string_view type_name(PropType type) noexcept {
    switch (type) {
        case PropType::Bool: return "bool";
        case PropType::Int16: return "int16";
        case PropType::Int32: return "int32";
        case PropType::Int64: return "int64";
        case PropType::Uint32: return "Uint32";
        case PropType::Real32: return "Real32";
        case PropType::Real64: return "Real64";
        case PropType::String: return "string";
    }
    return "Real64";
}

bool is_real(PropType type) noexcept {
    return type == PropType::Real32 || type == PropType::Real64;
}

std::string value_text(PropType type, const PropValue& value) {
    if (const auto* text = std::get_if<std::string>(&value)) {
        return *text;
    }
    if (const auto* flag = std::get_if<bool>(&value)) {
        return *flag ? "True" : "False";
    }
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        if (is_real(type)) {
            return real_text(static_cast<double>(*integer));
        }
        return std::to_string(*integer);
    }
    const double real = std::get<double>(value);
    if (is_real(type)) {
        return real_text(real);
    }
    return std::to_string(static_cast<std::int64_t>(std::llround(real)));
}

}  // namespace

std::string real_text(double value) {
    if (value == 0) {
        return "0";  // also -0
    }
    char buffer[64];
    // Values read from f32 fields print as the float they are ("0.3", not
    // "0.30000001192092896"), so the authoring tool stores the same float again.
    const auto as_float = static_cast<float>(value);
    const auto [end, error] = static_cast<double>(as_float) == value
                                  ? std::to_chars(std::begin(buffer), std::end(buffer), as_float)
                                  : std::to_chars(std::begin(buffer), std::end(buffer), value);
    if (error != std::errc{}) {
        return "0";
    }
    return std::string(buffer, end);
}

XmlElement property_xml(const Property& property) {
    XmlElement element("Property");
    element.attr("Name", property.name).attr("Type", std::string(type_name(property.type)));
    if (property.value && property.linked) {
        element.add("ValueList").add("Value").text(value_text(property.type, *property.value));
    } else if (property.value) {
        element.attr("Value", value_text(property.type, *property.value));
    }
    if (property.modifier) {
        XmlElement& modifier = element.add("ModifierList").add("ModifierInfo").add("Modifier");
        modifier.attr("Name", "").attr("ID", property.modifier->id.text());
        XmlElement& list = modifier.add("PropertyList");
        list.add(property_xml({"Enabled", PropType::Bool, true}));
        list.add(property_xml({"Max", PropType::Real64, property.modifier->max}));
        list.add(property_xml({"Min", PropType::Real64, property.modifier->min}));
    }
    if (!property.rtpcs.empty()) {
        XmlElement& list = element.add("RTPCList");
        for (const XmlElement& rtpc : property.rtpcs) {
            list.add(rtpc);
        }
    }
    return element;
}

XmlElement object_ref(const ObjectRef& target, std::string element) {
    XmlElement ref(std::move(element));
    ref.attr("Name", target.name).attr("ID", target.id.text());
    if (target.work_unit) {
        ref.attr("WorkUnitID", target.work_unit->text());
    }
    return ref;
}

ProjectObject::ProjectObject(std::string type, std::string name, Guid id, std::optional<std::uint32_t> short_id)
    : type_(std::move(type)), name_(std::move(name)), id_(id), short_id_(short_id) {}

void ProjectObject::attr(std::string key, std::string value) {
    attributes_.emplace_back(std::move(key), std::move(value));
}

Property& ProjectObject::property(std::string name, PropType type, bool linked) {
    const auto it = std::ranges::find(properties_, name, &Property::name);
    if (it != properties_.end()) {
        return *it;
    }
    return properties_.emplace_back(Property{std::move(name), type, std::nullopt, linked});
}

void ProjectObject::set(std::string name, PropType type, PropValue value, bool linked) {
    // Keeps the randomizer and RTPCs of the property.
    Property& property = this->property(std::move(name), type, linked);
    property.type = type;
    property.linked = linked;
    property.value = std::move(value);
}

void ProjectObject::set_modifier(std::string name, PropType type, PropValue value, bool linked, Modifier modifier) {
    Property& property = this->property(std::move(name), type, linked);
    if (!property.value) {
        property.value = std::move(value);
    }
    property.modifier = modifier;
}

void ProjectObject::add_rtpc(std::string name, PropType type, bool linked, XmlElement rtpc) {
    property(std::move(name), type, linked).rtpcs.push_back(std::move(rtpc));
}

bool ProjectObject::has(std::string_view name) const {
    return std::ranges::find(properties_, name, &Property::name) != properties_.end();
}

void ProjectObject::reference(std::string name, ObjectRef target) {
    set_reference(std::move(name), object_ref(target));
}

void ProjectObject::custom_reference(std::string name, const ProjectObject& target) {
    XmlElement custom("Custom");
    custom.add(target.to_xml());
    set_reference(std::move(name), std::move(custom));
}

void ProjectObject::set_reference(std::string name, XmlElement content) {
    const auto it = std::ranges::find(references_, name, &std::pair<std::string, XmlElement>::first);
    if (it != references_.end()) {
        it->second = std::move(content);
    } else {
        references_.emplace_back(std::move(name), std::move(content));
    }
}

bool ProjectObject::has_reference(std::string_view name) const {
    return std::ranges::any_of(references_, [&](const auto& item) { return item.first == name; });
}

ProjectObject& ProjectObject::add_child(ProjectObject child) {
    return children_.emplace_back(std::move(child));
}

XmlElement& ProjectObject::section(std::string name) {
    for (XmlElement& section : sections_) {
        if (section.name() == name) {
            return section;
        }
    }
    return sections_.emplace_back(std::move(name));
}

XmlElement& ProjectObject::inner(std::string name) {
    return inner_.emplace_back(std::move(name));
}

XmlElement ProjectObject::to_xml() const {
    XmlElement element(type_);
    element.attr("Name", name_).attr("ID", id_.text());
    if (short_id_) {
        element.attr("ShortID", std::to_string(*short_id_));
    }
    for (const auto& [key, value] : attributes_) {
        element.attr(key, value);
    }

    if (!properties_.empty()) {
        // Properties are kept sorted by name.
        std::vector<const Property*> sorted;
        for (const Property& property : properties_) {
            sorted.push_back(&property);
        }
        std::ranges::sort(sorted, {}, [](const Property* property) { return property->name; });
        XmlElement& list = element.add("PropertyList");
        for (const Property* property : sorted) {
            list.add(property_xml(*property));
        }
    }
    if (!references_.empty()) {
        std::vector<const std::pair<std::string, XmlElement>*> sorted;
        for (const auto& item : references_) {
            sorted.push_back(&item);
        }
        std::ranges::sort(sorted, {}, [](const auto* item) { return item->first; });
        XmlElement& list = element.add("ReferenceList");
        for (const auto* item : sorted) {
            list.add("Reference").attr("Name", item->first).add(item->second);
        }
    }
    for (const XmlElement& inner : inner_) {
        element.add(inner);
    }
    if (!children_.empty()) {
        XmlElement& list = element.add("ChildrenList");
        for (const ProjectObject& child : children_) {
            list.add(child.to_xml());
        }
    }
    for (const XmlElement& section : sections_) {
        element.add(section);
    }
    return element;
}

}  // namespace wq::project
