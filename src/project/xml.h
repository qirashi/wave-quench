#pragma once

#include <list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A small XML tree written the way project files are: UTF-8
// without BOM, LF line ends, tab indents, self-closed empty elements.

namespace wq::project {

class XmlElement {
public:
    explicit XmlElement(std::string name) : name_(std::move(name)) {}

    const std::string& name() const noexcept { return name_; }
    void rename(std::string name) { name_ = std::move(name); }

    XmlElement& attr(std::string key, std::string value);
    std::string_view attribute(std::string_view key) const noexcept;
    void replace_attribute(std::string_view key, std::string value);
    // Text content; an element with empty text is written as <a></a>.
    XmlElement& text(std::string value);
    std::string_view text() const noexcept { return text_ ? std::string_view(*text_) : std::string_view{}; }

    // A new child at the end. References stay valid when more are added.
    XmlElement& add(std::string name);
    XmlElement& add(XmlElement child);
    bool has_children() const noexcept { return !children_.empty(); }
    const std::list<XmlElement>& children() const noexcept { return children_; }
    std::list<XmlElement>& children() noexcept { return children_; }

    // The whole element, indented `depth` tabs, ending with a line break.
    void write(std::string& out, int depth) const;

private:
    std::string name_;
    std::vector<std::pair<std::string, std::string>> attributes_;
    std::optional<std::string> text_;
    std::list<XmlElement> children_;  // list: references stay valid, allows the incomplete type
};

// "<?xml ...?>" and the root element.
std::string xml_document(const XmlElement& root);

std::string xml_escape(std::string_view text, bool attribute);

}  // namespace wq::project
