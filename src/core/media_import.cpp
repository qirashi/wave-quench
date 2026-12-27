#include "core/name_bases.h"

#include "core/files.h"
#include "core/strings.h"

#include <wwiser/parser.h>

#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace wq {
namespace {

using Paths = std::map<std::uint32_t, std::string>;

constexpr std::size_t kMaxJsonDepth = 512;

void collect(Paths& paths, std::int64_t id, std::string_view wav) {
    if (id <= 0 || id >= UINT32_MAX) {
        return;
    }
    auto path = media_base_path(wav);
    if (path.empty()) {
        return;
    }
    const auto [it, fresh] = paths.try_emplace(static_cast<std::uint32_t>(id));
    if (fresh) {
        it->second = std::move(path);
    } else if (!it->second.empty() && lowercase(it->second) != lowercase(path)) {
        it->second.clear();  // v2 cannot distinguish conflicting languages or reports
    }
}

std::uint32_t parse_id(std::string_view text) {
    std::uint32_t id = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
    return error == std::errc{} && end == text.data() + text.size() ? id : 0;
}

void append_utf8(std::string& out, std::uint32_t codepoint) {
    if (codepoint <= 0x7F) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else if (codepoint <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    } else if (codepoint <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3F)));
    }
}

std::optional<std::uint16_t> parse_hex4(std::string_view text) {
    if (text.size() != 4) {
        return std::nullopt;
    }
    std::uint16_t value = 0;
    for (const char c : text) {
        value <<= 4;
        if (c >= '0' && c <= '9') {
            value |= static_cast<std::uint16_t>(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            value |= static_cast<std::uint16_t>(c - 'a' + 10);
        } else if (c >= 'A' && c <= 'F') {
            value |= static_cast<std::uint16_t>(c - 'A' + 10);
        } else {
            return std::nullopt;
        }
    }
    return value;
}

class JsonScanner {
public:
    JsonScanner(std::string_view text, const std::filesystem::path& file, Paths& paths)
        : text_(text), file_(file), paths_(paths) {}

    void parse() {
        skip_ws();
        parse_value(0);
        skip_ws();
        if (pos_ != text_.size()) {
            throw invalid();
        }
    }

private:
    std::runtime_error invalid() const {
        return std::runtime_error("invalid or incomplete JSON: " + wwiser::path_to_utf8(file_));
    }

    void skip_ws() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool at(char c) const { return pos_ < text_.size() && text_[pos_] == c; }

    void consume(char c) {
        if (!at(c)) {
            throw invalid();
        }
        ++pos_;
    }

    void parse_literal(std::string_view literal) {
        if (!text_.substr(pos_).starts_with(literal)) {
            throw invalid();
        }
        pos_ += literal.size();
    }

    void parse_string(std::string* out) {
        consume('"');
        if (out) {
            out->clear();
        }
        while (pos_ < text_.size()) {
            const unsigned char ch = static_cast<unsigned char>(text_[pos_++]);
            if (ch == '"') {
                return;
            }
            if (ch < 0x20) {
                throw invalid();
            }
            if (ch != '\\') {
                if (out) {
                    out->push_back(static_cast<char>(ch));
                }
                continue;
            }
            if (pos_ >= text_.size()) {
                throw invalid();
            }
            const char esc = text_[pos_++];
            switch (esc) {
                case '"':
                case '\\':
                case '/':
                    if (out) {
                        out->push_back(esc);
                    }
                    break;
                case 'b':
                    if (out) {
                        out->push_back('\b');
                    }
                    break;
                case 'f':
                    if (out) {
                        out->push_back('\f');
                    }
                    break;
                case 'n':
                    if (out) {
                        out->push_back('\n');
                    }
                    break;
                case 'r':
                    if (out) {
                        out->push_back('\r');
                    }
                    break;
                case 't':
                    if (out) {
                        out->push_back('\t');
                    }
                    break;
                case 'u': {
                    if (pos_ + 4 > text_.size()) {
                        throw invalid();
                    }
                    const auto high = parse_hex4(text_.substr(pos_, 4));
                    if (!high) {
                        throw invalid();
                    }
                    pos_ += 4;
                    std::uint32_t codepoint = *high;
                    if (codepoint >= 0xD800 && codepoint <= 0xDBFF) {
                        if (pos_ + 6 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u') {
                            throw invalid();
                        }
                        const auto low = parse_hex4(text_.substr(pos_ + 2, 4));
                        if (!low || *low < 0xDC00 || *low > 0xDFFF) {
                            throw invalid();
                        }
                        pos_ += 6;
                        codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (*low - 0xDC00);
                    } else if (codepoint >= 0xDC00 && codepoint <= 0xDFFF) {
                        throw invalid();
                    }
                    if (out) {
                        append_utf8(*out, codepoint);
                    }
                    break;
                }
                default: throw invalid();
            }
        }
        throw invalid();
    }

    // Strict RFC 8259 number; returns value only if it is an exact integer in (0, UINT32_MAX).
    std::optional<std::int64_t> parse_number() {
        const std::size_t start = pos_;
        bool is_int = true;
        if (at('-')) {
            is_int = false;
            ++pos_;
        }
        if (pos_ >= text_.size()) {
            throw invalid();
        }
        if (text_[pos_] == '0') {
            ++pos_;
        } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
        } else {
            throw invalid();
        }
        if (at('.')) {
            is_int = false;
            ++pos_;
            const std::size_t frac = pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
            if (pos_ == frac) {
                throw invalid();
            }
        }
        if (at('e') || at('E')) {
            is_int = false;
            ++pos_;
            if (at('+') || at('-')) {
                ++pos_;
            }
            const std::size_t exp = pos_;
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') {
                ++pos_;
            }
            if (pos_ == exp) {
                throw invalid();
            }
        }
        if (!is_int) {
            return std::nullopt;
        }
        const auto id = parse_id(text_.substr(start, pos_ - start));
        return id == 0 ? std::nullopt : std::optional<std::int64_t>(id);
    }

    void parse_object(std::size_t depth) {
        consume('{');
        skip_ws();
        std::optional<std::int64_t> id;
        std::string short_name;
        if (at('}')) {
            ++pos_;
            return;
        }
        std::string key;
        std::string value_text;
        for (;;) {
            skip_ws();
            if (!at('"')) {
                throw invalid();
            }
            parse_string(&key);
            skip_ws();
            consume(':');
            skip_ws();
            if (key == "Id" && !at('{') && !at('[')) {
                if (at('"')) {
                    parse_string(&value_text);
                    if (const auto parsed = parse_id(value_text); parsed != 0) {
                        id = parsed;
                    }
                } else if (at('-') || (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9')) {
                    if (const auto parsed = parse_number()) {
                        id = parsed;
                    }
                } else {
                    parse_value(depth + 1);
                }
            } else if (key == "ShortName" && at('"')) {
                parse_string(&short_name);
            } else {
                parse_value(depth + 1);
            }
            skip_ws();
            if (at('}')) {
                ++pos_;
                if (id && !short_name.empty()) {
                    collect(paths_, *id, short_name);
                }
                return;
            }
            consume(',');
        }
    }

    void parse_array(std::size_t depth) {
        consume('[');
        skip_ws();
        if (at(']')) {
            ++pos_;
            return;
        }
        for (;;) {
            skip_ws();
            parse_value(depth + 1);
            skip_ws();
            if (at(']')) {
                ++pos_;
                return;
            }
            consume(',');
        }
    }

    void parse_value(std::size_t depth) {
        if (depth > kMaxJsonDepth || pos_ >= text_.size()) {
            throw invalid();
        }
        const char c = text_[pos_];
        if (c == '{') {
            parse_object(depth);
        } else if (c == '[') {
            parse_array(depth);
        } else if (c == '"') {
            parse_string(nullptr);
        } else if (c == 't') {
            parse_literal("true");
        } else if (c == 'f') {
            parse_literal("false");
        } else if (c == 'n') {
            parse_literal("null");
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            parse_number();
        } else {
            throw invalid();
        }
    }

    std::string_view text_;
    const std::filesystem::path& file_;
    Paths& paths_;
    std::size_t pos_ = 0;
};

void read_json(Paths& paths, const std::filesystem::path& file) {
    const auto bytes = read_bytes(file);
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    JsonScanner(text, file, paths).parse();
}

bool is_xml_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Find '>' outside single- or double-quoted attribute values.
std::size_t find_tag_end(std::string_view text) {
    char quote = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quote) {
            if (c == quote) {
                quote = 0;
            }
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '>') {
            return i;
        }
    }
    return text.npos;
}

std::uint32_t file_id(std::string_view tag) {
    std::size_t pos = 0;
    // Skip element name.
    while (pos < tag.size() && !is_xml_space(tag[pos])) {
        ++pos;
    }
    while (pos < tag.size()) {
        while (pos < tag.size() && is_xml_space(tag[pos])) {
            ++pos;
        }
        const std::size_t name_start = pos;
        while (pos < tag.size() && !is_xml_space(tag[pos]) && tag[pos] != '=') {
            ++pos;
        }
        const std::string_view attr_name = tag.substr(name_start, pos - name_start);
        while (pos < tag.size() && is_xml_space(tag[pos])) {
            ++pos;
        }
        if (pos >= tag.size() || tag[pos] != '=') {
            continue;
        }
        ++pos;
        while (pos < tag.size() && is_xml_space(tag[pos])) {
            ++pos;
        }
        if (pos >= tag.size() || (tag[pos] != '"' && tag[pos] != '\'')) {
            return 0;
        }
        const char quote = tag[pos++];
        const std::size_t value_start = pos;
        const std::size_t value_end = tag.find(quote, value_start);
        if (value_end == tag.npos) {
            return 0;
        }
        pos = value_end + 1;
        if (attr_name == "Id") {
            return parse_id(tag.substr(value_start, value_end - value_start));
        }
    }
    return 0;
}

std::optional<std::uint32_t> parse_numeric_entity(std::string_view body) {
    if (body.empty()) {
        return std::nullopt;
    }
    int base = 10;
    if (body[0] == 'x' || body[0] == 'X') {
        base = 16;
        body.remove_prefix(1);
    }
    if (body.empty()) {
        return std::nullopt;
    }
    std::uint32_t value = 0;
    const auto [end, error] = std::from_chars(body.data(), body.data() + body.size(), value, base);
    if (error != std::errc{} || end != body.data() + body.size() || value == 0 || value > 0x10FFFF) {
        return std::nullopt;
    }
    return value;
}

// Single-pass XML entity decoder (named + decimal/hex numeric references).
std::string xml_decode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] != '&') {
            out.push_back(text[i++]);
            continue;
        }
        const auto semi = text.find(';', i + 1);
        if (semi == text.npos || semi - i > 12) {
            out.push_back(text[i++]);
            continue;
        }
        const std::string_view entity = text.substr(i + 1, semi - i - 1);
        if (entity == "quot") {
            out.push_back('"');
        } else if (entity == "apos") {
            out.push_back('\'');
        } else if (entity == "lt") {
            out.push_back('<');
        } else if (entity == "gt") {
            out.push_back('>');
        } else if (entity == "amp") {
            out.push_back('&');
        } else if (entity.starts_with('#')) {
            if (const auto cp = parse_numeric_entity(entity.substr(1))) {
                append_utf8(out, *cp);
            } else {
                out.append(text.substr(i, semi - i + 1));
            }
        } else {
            out.append(text.substr(i, semi - i + 1));
        }
        i = semi + 1;
    }
    return out;
}

// Reads text (and CDATA sections) inside an already-opened <ShortName> element until </ShortName>.
std::optional<std::string> read_short_name(std::string_view& text) {
    std::string value;
    for (;;) {
        const auto open = text.find('<');
        if (open == text.npos) {
            return std::nullopt;
        }
        value += xml_decode(text.substr(0, open));
        const auto after = text.substr(open);
        if (after.starts_with("</ShortName>")) {
            text.remove_prefix(open);
            return value;
        }
        if (after.starts_with("<![CDATA[")) {
            const auto cdata = after.substr(9);
            const auto end = cdata.find("]]>");
            if (end == cdata.npos) {
                return std::nullopt;
            }
            value += cdata.substr(0, end);
            text.remove_prefix(open + 9 + end + 3);
            continue;
        }
        if (after.starts_with("<!--")) {
            const auto comment = after.substr(4);
            const auto end = comment.find("-->");
            if (end == comment.npos) {
                return std::nullopt;
            }
            text.remove_prefix(open + 4 + end + 3);
            continue;
        }
        text.remove_prefix(open);
        return std::nullopt;
    }
}

// Only File/ShortName is relevant. Scan by element so even a compact report needs no XML tree.
void read_xml(Paths& paths, const std::filesystem::path& file) {
    const auto bytes = read_bytes(file);
    std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    std::vector<std::string_view> parents;
    const auto invalid = [&] { return std::runtime_error("invalid or incomplete XML: " + wwiser::path_to_utf8(file)); };
    std::uint32_t id = 0;
    while (true) {
        const auto open = text.find('<');
        if (open == text.npos) {
            break;
        }
        text.remove_prefix(open + 1);
        std::size_t end = text.npos;
        std::size_t skip = 1;
        if (text.starts_with("!--")) {
            end = text.find("-->");
            skip = 3;
        } else if (text.starts_with("![CDATA[")) {
            end = text.find("]]>");
            skip = 3;
        } else {
            end = find_tag_end(text);
        }
        if (end == text.npos) {
            throw invalid();
        }
        const auto tag = text.substr(0, end);
        text.remove_prefix(end + skip);
        if (tag.starts_with('!') || tag.starts_with('?') || tag.ends_with('/')) {
            continue;
        }
        const auto name = tag.substr(0, tag.find_first_of(" \t\r\n"));
        if (name.starts_with('/')) {
            if (parents.empty() || parents.back() != name.substr(1)) {
                throw invalid();
            }
            parents.pop_back();
            if (name == "/File") {
                id = 0;
            }
            continue;
        }
        if (name == "File") {
            id = file_id(tag);
        } else if (id && name == "ShortName" && !parents.empty() && parents.back() == "File") {
            if (const auto short_name = read_short_name(text)) {
                collect(paths, id, *short_name);
            }
        }
        parents.push_back(name);
    }
    if (!parents.empty()) {
        throw invalid();
    }
}

}  // namespace

MediaImportResult import_media_base(std::span<const std::filesystem::path> reports,
                                    const std::filesystem::path& output) {
    if (std::filesystem::exists(output)) {
        throw std::runtime_error("output already exists: " + wwiser::path_to_utf8(output));
    }
    Paths paths;
    for (const auto& file : reports) {
        const auto ext = lowercase(wwiser::path_to_utf8(file.extension()));
        if (ext == ".xml") {
            read_xml(paths, file);
        } else if (ext == ".json") {
            read_json(paths, file);
        } else {
            throw std::runtime_error("unsupported report: " + wwiser::path_to_utf8(file));
        }
    }
    std::string text = "@version 2\n[Media]\n";
    MediaImportResult result;
    for (const auto& [id, path] : paths) {
        if (path.empty()) {
            ++result.skipped_conflicts;
        } else {
            text += std::to_string(id) + " " + path + "\n";
            ++result.written;
        }
    }
    if (!result.written) {
        throw std::runtime_error("no unambiguous WAV paths in the reports");
    }
    if (std::filesystem::exists(output)) {
        throw std::runtime_error("output already exists: " + wwiser::path_to_utf8(output));
    }
    write_bytes(output, {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
    return result;
}

}  // namespace wq
