#include "core/mod_project_json.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <concepts>
#include <format>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace wq {
namespace {

// ---------------------------------------------------------------- descriptions

enum class Write : std::uint8_t {
    IfSet,   // left out while it has its default value
    Always,  // what tells the rest apart
};

template <class T, class M>
struct Member {
    std::string_view name;
    M T::* pointer;
    Write write = Write::IfSet;
};

template <class T, class M>
constexpr Member<T, M> member(std::string_view name, M T::* pointer, Write write = Write::IfSet) {
    return {name, pointer, write};
}

constexpr auto members(const ProjectFile*) {
    return std::tuple{member("path", &ProjectFile::path, Write::Always), member("bank", &ProjectFile::bank),
                      member("language", &ProjectFile::language)};
}

constexpr auto members(const FieldPath*) {
    return std::tuple{member("object", &FieldPath::object), member("steps", &FieldPath::steps, Write::Always),
                      member("part", &FieldPath::part)};
}

constexpr auto members(const ReflectPoint*) {
    return std::tuple{member("x", &ReflectPoint::x, Write::Always),
                      member("stored_y", &ReflectPoint::stored_y, Write::Always),
                      member("shape", &ReflectPoint::shape, Write::Always)};
}

constexpr auto members(const ChangeRecord*) {
    using R = ChangeRecord;
    return std::tuple{member("kind", &R::kind, Write::Always),
                      member("file", &R::file, Write::Always),
                      member("media", &R::media),
                      member("language", &R::language),
                      member("original", &R::original),
                      member("wem", &R::wem),
                      member("source", &R::source),
                      member("source_path", &R::source_path),
                      member("path", &R::path),
                      member("block", &R::block),
                      member("original_value", &R::original_value),
                      member("value", &R::value),
                      member("container", &R::container),
                      member("object", &R::object),
                      member("like", &R::like),
                      member("switch", &R::switch_id),
                      member("from_switch", &R::from_switch),
                      member("from_container", &R::from_container),
                      member("rule", &R::rule),
                      member("keys", &R::keys),
                      member("from_keys", &R::from_keys),
                      member("property", &R::property),
                      member("index", &R::index),
                      member("reflect_points", &R::reflect_points),
                      member("other_value", &R::other_value),
                      member("drop_references", &R::drop_references),
                      member("storage", &R::storage),
                      member("package", &R::package)};
}

constexpr auto members(const ModProject*) {
    using P = ModProject;
    return std::tuple{
        member("format", &P::format, Write::Always),  member("game_folder", &P::game_folder, Write::Always),
        member("mod_folder", &P::mod_folder),         member("export_in_place", &P::export_in_place),
        member("keep_structure", &P::keep_structure), member("verify_export", &P::verify_export),
        member("bank_header", &P::bank_header),       member("whole_folder", &P::whole_folder),
        member("files", &P::files),                   member("voice_language", &P::voice_language),
        member("xorpad", &P::xorpad),                 member("xorpad_recovered", &P::xorpad_recovered),
        member("changes", &P::changes, Write::Always)};
}

template <class T>
concept Described = requires { members(static_cast<const T*>(nullptr)); };

template <class T>
struct EnumName {
    T value;
    std::string_view name;
};

constexpr std::array kRecordKinds{
    EnumName<RecordKind>{RecordKind::Media, "media"},
    EnumName<RecordKind>{RecordKind::Field, "field"},
    EnumName<RecordKind>{RecordKind::VariantAdded, "variant_added"},
    EnumName<RecordKind>{RecordKind::VariantRemoved, "variant_removed"},
    EnumName<RecordKind>{RecordKind::SwitchMoved, "switch_moved"},
    EnumName<RecordKind>{RecordKind::RuleCopied, "rule_copied"},
    EnumName<RecordKind>{RecordKind::RuleRemoved, "rule_removed"},
    EnumName<RecordKind>{RecordKind::PathAdded, "path_added"},
    EnumName<RecordKind>{RecordKind::PathMoved, "path_moved"},
    EnumName<RecordKind>{RecordKind::PathRemoved, "path_removed"},
    EnumName<RecordKind>{RecordKind::PropAdded, "prop_added"},
    EnumName<RecordKind>{RecordKind::PropRemoved, "prop_removed"},
    EnumName<RecordKind>{RecordKind::RangeAdded, "range_added"},
    EnumName<RecordKind>{RecordKind::PointAdded, "point_added"},
    EnumName<RecordKind>{RecordKind::PointRemoved, "point_removed"},
    EnumName<RecordKind>{RecordKind::TrackChildAdded, "track_child_added"},
    EnumName<RecordKind>{RecordKind::TrackChildRemoved, "track_child_removed"},
    EnumName<RecordKind>{RecordKind::ChildMoved, "child_moved"},
    EnumName<RecordKind>{RecordKind::UnusedMediaRemoved, "unused_media_removed"},
    EnumName<RecordKind>{RecordKind::MatrixReverb, "matrix_reverb"},
    EnumName<RecordKind>{RecordKind::ReflectCurve, "reflect_curve"},
};

constexpr std::array kStorages{
    EnumName<wwiser::MediaStorage>{wwiser::MediaStorage::Bank, "bank"},
    EnumName<wwiser::MediaStorage>{wwiser::MediaStorage::Prefetch, "prefetch"},
    EnumName<wwiser::MediaStorage>{wwiser::MediaStorage::Streamed, "streamed"},
};

constexpr std::array kHeaderModes{
    EnumName<HeaderMode>{HeaderMode::Keep, "keep"},
    EnumName<HeaderMode>{HeaderMode::Encrypt, "encrypt"},
    EnumName<HeaderMode>{HeaderMode::Plain, "plain"},
};

constexpr const auto& enum_names(const RecordKind*) {
    return kRecordKinds;
}
constexpr const auto& enum_names(const wwiser::MediaStorage*) {
    return kStorages;
}
constexpr const auto& enum_names(const HeaderMode*) {
    return kHeaderModes;
}

template <class T>
concept Named = std::is_enum_v<T> && requires { enum_names(static_cast<const T*>(nullptr)); };

template <class T>
struct IsOptional : std::false_type {};
template <class T>
struct IsOptional<std::optional<T>> : std::true_type {};
template <class T>
struct IsVector : std::false_type {};
template <class T>
struct IsVector<std::vector<T>> : std::true_type {};

// ---------------------------------------------------------------- writing

class Encoder {
public:
    explicit Encoder(const std::filesystem::path& file) : file_(file) {}

    json::Value operator()(const std::string& value) const { return value; }
    json::Value operator()(bool value) const { return value; }
    json::Value operator()(float value) const { return static_cast<double>(value); }
    json::Value operator()(std::int64_t value) const { return value; }
    json::Value operator()(std::uint8_t value) const { return std::int64_t{value}; }
    json::Value operator()(std::uint32_t value) const { return std::int64_t{value}; }
    json::Value operator()(std::uint64_t value) const { return value; }
    json::Value operator()(const std::filesystem::path& value) const {
        return value.empty() ? std::string() : project_path_text(value, file_);
    }

    // {"i": -5}, {"u": 7}, {"f": 0.5}, {"s": "text"}, {"fourcc": "BKHD"}: the
    // type of a field's value stays what it was.
    json::Value operator()(const wwiser::FieldValue& value) const {
        const auto one = [](std::string key, json::Value member) {
            json::Object object;
            object.emplace_back(std::move(key), std::move(member));
            return object;
        };
        if (const auto* number = std::get_if<std::int64_t>(&value)) {
            return one("i", *number);
        }
        if (const auto* big = std::get_if<std::uint64_t>(&value)) {
            return one("u", *big);
        }
        if (const auto* real = std::get_if<double>(&value)) {
            return one("f", *real);
        }
        if (const auto* text = std::get_if<std::string>(&value)) {
            return one("s", *text);
        }
        const auto& tag = std::get<wwiser::FourCC>(value);
        return one("fourcc", std::string(tag.bytes.begin(), tag.bytes.end()));
    }

    template <Named T>
    json::Value operator()(T value) const {
        const auto& names = enum_names(static_cast<const T*>(nullptr));
        const auto found = std::ranges::find(names, value, &EnumName<T>::value);
        return std::string(found == names.end() ? std::string_view() : found->name);
    }

    template <class T>
    json::Value operator()(const std::optional<T>& value) const {
        return value ? (*this)(*value) : json::Value();
    }

    template <class T>
    json::Value operator()(const std::vector<T>& values) const {
        json::Array array;
        array.reserve(values.size());
        for (const auto& value : values) {
            array.push_back((*this)(value));
        }
        return array;
    }

    template <Described T>
    json::Value operator()(const T& value) const {
        static const T defaults{};
        json::Object object;
        std::apply(
            [&](const auto&... described) {
                const auto add = [&](const auto& m) {
                    const auto& field = value.*(m.pointer);
                    if (m.write == Write::Always || !(field == defaults.*(m.pointer))) {
                        object.emplace_back(std::string(m.name), (*this)(field));
                    }
                };
                (add(described), ...);
            },
            members(static_cast<const T*>(nullptr)));
        return object;
    }

private:
    const std::filesystem::path& file_;
};

// ---------------------------------------------------------------- reading

[[noreturn]] void bad(std::string_view what) {
    throw std::runtime_error(std::format("project.json: {}", what));
}

class Decoder {
public:
    explicit Decoder(const std::filesystem::path& file) : file_(file) {}

    void operator()(const json::Value& value, std::string& out) const {
        const auto* text = value.as<std::string>();
        out = text ? *text : bad_type<std::string>("text");
    }
    void operator()(const json::Value& value, bool& out) const {
        const auto* flag = value.as<bool>();
        out = flag ? *flag : bad_type<bool>("true or false");
    }
    void operator()(const json::Value& value, float& out) const {
        if (const auto* real = value.as<double>()) {
            out = static_cast<float>(*real);
        } else {
            out = static_cast<float>(read<std::int64_t>(value));
        }
    }
    void operator()(const json::Value& value, std::int64_t& out) const {
        const auto* number = value.as<std::int64_t>();
        out = number ? *number : bad_type<std::int64_t>("a whole number");
    }
    void operator()(const json::Value& value, std::uint8_t& out) const {
        const auto* number = value.as<std::int64_t>();
        out = number && *number >= 0 && *number <= UINT8_MAX ? static_cast<std::uint8_t>(*number)
                                                             : bad_type<std::uint8_t>("a byte (0 to 255)");
    }
    void operator()(const json::Value& value, std::uint32_t& out) const {
        const auto* number = value.as<std::int64_t>();
        out = number && *number >= 0 && *number <= 0xFFFFFFFF ? static_cast<std::uint32_t>(*number)
                                                              : bad_type<std::uint32_t>("a 32-bit number");
    }
    void operator()(const json::Value& value, std::uint64_t& out) const {
        if (const auto* number = value.as<std::int64_t>(); number && *number >= 0) {
            out = static_cast<std::uint64_t>(*number);
        } else if (const auto* big = value.as<std::uint64_t>()) {
            out = *big;
        } else {
            bad("a whole number above 0 expected");
        }
    }
    void operator()(const json::Value& value, std::filesystem::path& out) const {
        std::string text;
        (*this)(value, text);
        out = text.empty() ? std::filesystem::path() : project_path(text, file_);
    }

    void operator()(const json::Value& value, wwiser::FieldValue& out) const {
        const auto* object = value.as<json::Object>();
        if (!object || object->size() != 1) {
            bad("a value of a field expected: {\"i\": 1}");
        }
        const auto& [key, member] = object->front();
        if (key == "i") {
            out = read<std::int64_t>(member);
        } else if (key == "u") {
            out = read<std::uint64_t>(member);
        } else if (key == "f") {
            if (const auto* real = member.as<double>()) {
                out = *real;
            } else {
                out = static_cast<double>(read<std::int64_t>(member));
            }
        } else if (key == "s") {
            out = read<std::string>(member);
        } else if (key == "fourcc") {
            out = wwiser::FourCC::from(read<std::string>(member));
        } else {
            bad(std::format("unknown type of a value \"{}\"", key));
        }
    }

    template <Named T>
    void operator()(const json::Value& value, T& out) const {
        const auto name = read<std::string>(value);
        const auto& names = enum_names(static_cast<const T*>(nullptr));
        const auto found = std::ranges::find(names, name, &EnumName<T>::name);
        if (found == names.end()) {
            bad(std::format("unknown value \"{}\"", name));
        }
        out = found->value;
    }

    template <class T>
    void operator()(const json::Value& value, std::optional<T>& out) const {
        if (value.as<std::nullptr_t>()) {
            out.reset();
            return;
        }
        out.emplace();
        (*this)(value, *out);
    }

    template <class T>
    void operator()(const json::Value& value, std::vector<T>& out) const {
        const auto* array = value.as<json::Array>();
        if (!array) {
            bad("a list expected");
        }
        out.clear();
        out.reserve(array->size());
        for (const auto& item : *array) {
            (*this)(item, out.emplace_back());
        }
    }

    // Members it doesn't know are left: a newer version may add some.
    template <Described T>
    void operator()(const json::Value& value, T& out) const {
        if (!value.as<json::Object>()) {
            bad("an object expected");
        }
        std::apply(
            [&](const auto&... described) {
                const auto take = [&](const auto& m) {
                    if (const auto* found = value.find(m.name)) {
                        try {
                            (*this)(*found, out.*(m.pointer));
                        } catch (const std::runtime_error& e) {
                            throw std::runtime_error(std::format("{} ({})", e.what(), m.name));
                        }
                    }
                };
                (take(described), ...);
            },
            members(static_cast<const T*>(nullptr)));
    }

private:
    template <class T>
    T read(const json::Value& value) const {
        T out{};
        (*this)(value, out);
        return out;
    }

    template <class T>
    [[noreturn]] static T bad_type(std::string_view expected) {
        bad(std::format("{} expected", expected));
    }

    const std::filesystem::path& file_;
};

}  // namespace

json::Value project_to_json(const ModProject& project, const std::filesystem::path& file) {
    return Encoder(file)(project);
}

ModProject project_from_json(const json::Value& value, const std::filesystem::path& file) {
    const auto* version = value.find("format");
    const auto* number = version ? version->as<std::int64_t>() : nullptr;
    if (!number) {
        bad("format must be a whole number");
    }
    if (*number < 1 || *number > kModProjectFormat) {
        throw std::runtime_error(std::format("{}: project format {} (this version reads up to {})",
                                             wwiser::path_to_utf8(file), *number, kModProjectFormat));
    }
    ModProject project;
    Decoder{file}(value, project);
    return project;
}

}  // namespace wq
