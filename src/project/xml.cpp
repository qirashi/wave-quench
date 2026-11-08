#include "project/xml.hpp"

namespace wwtools::project {

XmlElement& XmlElement::attr(std::string key, std::string value) {
    attributes_.emplace_back(std::move(key), std::move(value));
    return *this;
}

XmlElement& XmlElement::text(std::string value) {
    text_ = std::move(value);
    return *this;
}

XmlElement& XmlElement::add(std::string name) {
    return children_.emplace_back(std::move(name));
}

XmlElement& XmlElement::add(XmlElement child) {
    return children_.emplace_back(std::move(child));
}

void XmlElement::write(std::string& out, int depth) const {
    out.append(static_cast<std::size_t>(depth), '\t');
    out += '<';
    out += name_;
    for (const auto& [key, value] : attributes_) {
        out += ' ';
        out += key;
        out += "=\"";
        out += xml_escape(value, true);
        out += '"';
    }
    if (children_.empty() && !text_) {
        out += "/>\n";
        return;
    }
    out += '>';
    if (text_) {
        out += xml_escape(*text_, false);
    }
    if (!children_.empty()) {
        out += '\n';
        for (const XmlElement& child : children_) {
            child.write(out, depth + 1);
        }
        out.append(static_cast<std::size_t>(depth), '\t');
    }
    out += "</";
    out += name_;
    out += ">\n";
}

std::string xml_document(const XmlElement& root) {
    std::string out = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
    root.write(out, 0);
    return out;
}

std::string xml_escape(std::string_view text, bool attribute) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"':
                out += attribute ? "&quot;" : "\"";
                break;
            default: out += c; break;
        }
    }
    return out;
}

}  // namespace wwtools::project
