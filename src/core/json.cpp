#include "core/json.h"

#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>
#include <system_error>

namespace wq::json {
namespace {

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Value document() {
        Value value = parse_value(0);
        skip_spaces();
        if (at_ < text_.size()) {
            fail("text after the value");
        }
        return value;
    }

private:
    static constexpr int kMaxDepth = 64;

    [[noreturn]] void fail(std::string_view what) const {
        throw std::runtime_error(std::format("JSON: {} at {}", what, at_));
    }

    void skip_spaces() {
        while (at_ < text_.size() &&
               (text_[at_] == ' ' || text_[at_] == '\t' || text_[at_] == '\r' || text_[at_] == '\n')) {
            ++at_;
        }
    }

    bool take(char c) {
        skip_spaces();
        if (at_ < text_.size() && text_[at_] == c) {
            ++at_;
            return true;
        }
        return false;
    }

    void expect(char c) {
        if (!take(c)) {
            fail(std::format("'{}' expected", c));
        }
    }

    bool take_word(std::string_view word) {
        if (text_.substr(at_).starts_with(word)) {
            at_ += word.size();
            return true;
        }
        return false;
    }

    Value parse_value(int depth) {
        if (depth > kMaxDepth) {
            fail("too deep");
        }
        skip_spaces();
        if (at_ >= text_.size()) {
            fail("value expected");
        }
        switch (text_[at_]) {
            case '{': return parse_object(depth);
            case '[': return parse_array(depth);
            case '"': return parse_string();
            default: break;
        }
        if (take_word("true")) {
            return true;
        }
        if (take_word("false")) {
            return false;
        }
        if (take_word("null")) {
            return nullptr;
        }
        return parse_number();
    }

    Value parse_object(int depth) {
        ++at_;
        Object object;
        if (take('}')) {
            return object;
        }
        do {
            skip_spaces();
            if (at_ >= text_.size() || text_[at_] != '"') {
                fail("key expected");
            }
            std::string key = parse_string();
            expect(':');
            object.emplace_back(std::move(key), parse_value(depth + 1));
        } while (take(','));
        expect('}');
        return object;
    }

    Value parse_array(int depth) {
        ++at_;
        Array array;
        if (take(']')) {
            return array;
        }
        do {
            array.push_back(parse_value(depth + 1));
        } while (take(','));
        expect(']');
        return array;
    }

    unsigned hex4() {
        if (at_ + 4 > text_.size()) {
            fail("short \\u escape");
        }
        unsigned code = 0;
        const auto result = std::from_chars(text_.data() + at_, text_.data() + at_ + 4, code, 16);
        if (result.ptr != text_.data() + at_ + 4) {
            fail("bad \\u escape");
        }
        at_ += 4;
        return code;
    }

    static void append_utf8(std::string& out, unsigned code) {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    unsigned escaped_code() {
        unsigned code = hex4();
        if (code >= 0xD800 && code < 0xDC00 && take_word("\\u")) {
            const unsigned low = hex4();
            code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
        }
        return code;
    }

    std::string parse_string() {
        ++at_;
        std::string out;
        while (true) {
            if (at_ >= text_.size()) {
                fail("unterminated string");
            }
            const char c = text_[at_++];
            if (c == '"') {
                return out;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_ >= text_.size()) {
                fail("unterminated escape");
            }
            switch (const char e = text_[at_++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': append_utf8(out, escaped_code()); break;
                default: fail(std::format("bad escape \\{}", e));
            }
        }
    }

    Value parse_number() {
        const std::size_t start = at_;
        while (at_ < text_.size() && std::string_view("+-0123456789.eE").find(text_[at_]) != std::string_view::npos) {
            ++at_;
        }
        const std::string_view number = text_.substr(start, at_ - start);
        if (number.empty()) {
            fail("value expected");
        }
        const char* first = number.data();
        const char* last = first + number.size();
        if (number.find_first_of(".eE") == std::string_view::npos) {
            std::int64_t signed_value = 0;
            if (std::from_chars(first, last, signed_value).ptr == last) {
                return signed_value;
            }
            std::uint64_t unsigned_value = 0;
            if (std::from_chars(first, last, unsigned_value).ptr == last) {
                return unsigned_value;
            }
        }
        double value = 0;
        if (std::from_chars(first, last, value).ptr != last) {
            fail("bad number");
        }
        return value;
    }

    std::string_view text_;
    std::size_t at_ = 0;
};

void write_string(std::string& out, std::string_view text) {
    out += '"';
    for (const char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    out += std::format("\\u{:04x}", static_cast<unsigned>(c));
                } else {
                    out += c;
                }
        }
    }
    out += '"';
}

void write_value(std::string& out, const Value& value, int indent);

void new_line(std::string& out, int indent) {
    out += '\n';
    out.append(static_cast<std::size_t>(indent) * 2, ' ');
}

// Arrays of plain values on one line: lists of ids stay short.
bool plain(const Array& array) {
    for (const auto& item : array) {
        if (item.as<Array>() || item.as<Object>()) {
            return false;
        }
    }
    return true;
}

void write_array(std::string& out, const Array& array, int indent) {
    out += '[';
    const bool one_line = plain(array);
    for (std::size_t i = 0; i < array.size(); ++i) {
        out += i == 0 ? "" : one_line ? ", " : ",";
        if (!one_line) {
            new_line(out, indent + 1);
        }
        write_value(out, array[i], indent + 1);
    }
    if (!one_line && !array.empty()) {
        new_line(out, indent);
    }
    out += ']';
}

void write_object(std::string& out, const Object& object, int indent) {
    out += '{';
    for (std::size_t i = 0; i < object.size(); ++i) {
        out += i == 0 ? "" : ",";
        new_line(out, indent + 1);
        write_string(out, object[i].first);
        out += ": ";
        write_value(out, object[i].second, indent + 1);
    }
    if (!object.empty()) {
        new_line(out, indent);
    }
    out += '}';
}

void write_value(std::string& out, const Value& value, int indent) {
    if (value.as<std::nullptr_t>()) {
        out += "null";
    } else if (const auto* flag = value.as<bool>()) {
        out += *flag ? "true" : "false";
    } else if (const auto* number = value.as<std::int64_t>()) {
        out += std::to_string(*number);
    } else if (const auto* big = value.as<std::uint64_t>()) {
        out += std::to_string(*big);
    } else if (const auto* real = value.as<double>()) {
        if (!std::isfinite(*real)) {
            throw std::runtime_error("JSON: a number that isn't finite");
        }
        // Shortest text that reads back the same; a dot keeps it a double.
        std::string text = std::format("{}", *real);
        if (text.find_first_of(".e") == std::string::npos) {
            text += ".0";
        }
        out += text;
    } else if (const auto* text = value.as<std::string>()) {
        write_string(out, *text);
    } else if (const auto* array = value.as<Array>()) {
        write_array(out, *array, indent);
    } else if (const auto* object = value.as<Object>()) {
        write_object(out, *object, indent);
    }
}

}  // namespace

const Value* Value::find(std::string_view key) const noexcept {
    const auto* object = as<Object>();
    if (!object) {
        return nullptr;
    }
    for (const auto& [name, member] : *object) {
        if (name == key) {
            return &member;
        }
    }
    return nullptr;
}

Value parse(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    return Parser(text).document();
}

std::string write(const Value& value) {
    std::string out;
    write_value(out, value, 0);
    out += '\n';
    return out;
}

}  // namespace wq::json
