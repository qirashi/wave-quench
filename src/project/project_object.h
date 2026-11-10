#pragma once

#include "project/guid.h"
#include "project/xml.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// One object of a work unit (Sound, Event, Bus...) before it is written:
// properties, references to other objects, children and extra sections
// (playlist, switch assignments, curves) in the order of ObjectDataSchema.

namespace wq::project {

// Property types of .wwu files.
// Real32: properties of plugins (Silence length, Vorbis quality); String: names
// (custom cues of music transitions).
enum class PropType : std::uint8_t { Bool, Int16, Int32, Uint32, Real32, Real64, String };

using PropValue = std::variant<bool, std::int64_t, double, std::string>;

// A random offset of a property each time the object plays (Randomizer).
struct Modifier {
    Guid id;
    double min = 0;
    double max = 0;
};

struct Property {
    std::string name;
    PropType type = PropType::Real64;
    // None: the default value, the property is written for its RTPCs only.
    std::optional<PropValue> value;
    // Linkable properties (per platform) are written as <ValueList>.
    bool linked = false;
    std::optional<Modifier> modifier;
    std::vector<XmlElement> rtpcs;  // <RTPC> elements of its <RTPCList>
};

// What a reference or an ItemRef points to.
struct ObjectRef {
    std::string name;
    Guid id;
    std::optional<Guid> work_unit;  // left out for refs inside the same object
};

class ProjectObject {
public:
    ProjectObject(std::string type, std::string name, Guid id, std::optional<std::uint32_t> short_id = std::nullopt);

    const std::string& type() const noexcept { return type_; }
    const std::string& name() const noexcept { return name_; }
    const Guid& id() const noexcept { return id_; }

    // An extra attribute of the element (AudioDevice PluginName...).
    void attr(std::string key, std::string value);

    // A property replaces one with the same name.
    void set(std::string name, PropType type, PropValue value, bool linked = false);
    bool has(std::string_view name) const;
    // Adds a randomizer to a property; a missing property gets `value`.
    void set_modifier(std::string name, PropType type, PropValue value, bool linked, Modifier modifier);
    // Adds an <RTPC> to a property; a missing property keeps its default value.
    void add_rtpc(std::string name, PropType type, bool linked, XmlElement rtpc);
    void reference(std::string name, ObjectRef target);
    // A reference to an object written inside it (<Custom>): an effect of its own.
    void custom_reference(std::string name, const ProjectObject& target);
    bool has_reference(std::string_view name) const;

    ProjectObject& add_child(ProjectObject child);
    std::vector<ProjectObject>& children() noexcept { return children_; }

    // Sections written after the children, in the order they are added; one
    // per name (a second call returns the same section).
    XmlElement& section(std::string name);
    // Elements written right after the properties of an AudioFileSource
    // (Language, AudioFile, MediaIDList), before the children.
    XmlElement& inner(std::string name);

    XmlElement to_xml() const;

private:
    // The property with that name, added without a value if missing.
    Property& property(std::string name, PropType type, bool linked);
    void set_reference(std::string name, XmlElement content);

    std::string type_;
    std::string name_;
    Guid id_;
    std::optional<std::uint32_t> short_id_;
    std::vector<std::pair<std::string, std::string>> attributes_;
    std::vector<Property> properties_;
    std::vector<std::pair<std::string, XmlElement>> references_;  // name, content of the <Reference>
    std::vector<XmlElement> inner_;
    std::vector<ProjectObject> children_;
    std::vector<XmlElement> sections_;
};

// <ObjectRef Name ID WorkUnitID/> (or another element name).
XmlElement object_ref(const ObjectRef& target, std::string element = "ObjectRef");

// <Property .../> as the .wwu files have it.
XmlElement property_xml(const Property& property);

// Real64 as the .wwu files have it: shortest form, no trailing zeros.
std::string real_text(double value);

}  // namespace wq::project
