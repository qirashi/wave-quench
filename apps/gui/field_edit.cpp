#include "field_edit.h"

#include "gui_text.h"
#include "qt_text.h"
#include "session.h"

#include <wwiser/format.h>

#include <cstdint>
#include <variant>

namespace wq::gui {
namespace {

// A value the field's table of names doesn't have, set over one it has: the
// game may not know it. Logged, not refused: the tables miss values real banks use.
void warn_unknown_value(Session& session, const EditTarget& target, const wwiser::FieldValue& before,
                        const wwiser::FieldValue& after) {
    const auto* format = target.block ? nullptr : target.field.formatter();
    const auto* names = format ? format->lookup_table() : nullptr;
    if (names && names->name_of(before) && !names->name_of(after)) {
        session.log(wwiser::LogLevel::Warning,
                    tx(Text::FieldEditUnknownValue).arg(target.name(), qs(wwiser::python_str(after))));
    }
}

std::optional<double> number_of(const wwiser::FieldValue& value) {
    if (const auto* integer = std::get_if<std::int64_t>(&value)) {
        return static_cast<double>(*integer);
    }
    if (const auto* unsigned_integer = std::get_if<std::uint64_t>(&value)) {
        return static_cast<double>(*unsigned_integer);
    }
    if (const auto* real = std::get_if<double>(&value)) {
        return *real;
    }
    return std::nullopt;
}

}  // namespace

bool editable(const wwiser::FieldRef& field) {
    const auto& stored = field.field();
    if (field.is_part() && stored.parts_from_other()) {
        return false;
    }
    return stored.type() != wwiser::FieldType::Gap && !stored.is_size();
}

wwiser::FieldValue EditTarget::value() const {
    const wwiser::FieldValue stored = block ? wq::read_block_value(field.field(), *block) : field.value();
    if (const auto* real = std::get_if<double>(&stored); real && scaling != wq::CurveScaling::None) {
        return wq::curve_y(*real, scaling);
    }
    return stored;
}

std::optional<wwiser::FieldValue> EditTarget::stored(const wwiser::FieldValue& shown) const {
    const auto* real = std::get_if<double>(&shown);
    if (!real || scaling == wq::CurveScaling::None) {
        return shown;
    }
    const auto value = wq::curve_stored(*real, scaling);
    return value ? std::optional<wwiser::FieldValue>(*value) : std::nullopt;
}

QString EditTarget::name() const {
    return qs(block ? block->name : field.name());
}

QString EditTarget::type_name() const {
    return qs(block ? std::string(wwiser::type_name(block->type)) : field.type_name());
}

bool EditTarget::editable() const {
    return field && (block ? !field.is_part() : gui::editable(field));
}

QString edit_text(const wwiser::FieldValue& value) {
    if (const auto* tag = std::get_if<wwiser::FourCC>(&value)) {
        return QString::fromLatin1(reinterpret_cast<const char*>(tag->bytes.data()), 4);
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
        return qs(*text);
    }
    return qs(wwiser::python_str(value));
}

std::optional<wwiser::FieldValue> parse_value(const wwiser::FieldValue& current, const QString& input) {
    const QString text = input.trimmed();
    bool ok = false;
    if (std::holds_alternative<std::int64_t>(current)) {
        const qlonglong value = text.toLongLong(&ok, 0);
        return ok ? std::optional<wwiser::FieldValue>(std::int64_t{value}) : std::nullopt;
    }
    if (std::holds_alternative<std::uint64_t>(current)) {
        const qulonglong value = text.toULongLong(&ok, 0);
        return ok ? std::optional<wwiser::FieldValue>(std::uint64_t{value}) : std::nullopt;
    }
    if (std::holds_alternative<double>(current)) {
        const double value = text.toDouble(&ok);
        return ok ? std::optional<wwiser::FieldValue>(value) : std::nullopt;
    }
    if (std::holds_alternative<std::string>(current)) {
        return wwiser::FieldValue(input.toStdString());
    }
    const QByteArray tag = text.toUtf8();
    if (tag.size() != 4) {
        return std::nullopt;
    }
    return wwiser::FieldValue(wwiser::FourCC::from(std::string_view(tag.constData(), 4)));
}

bool apply_text(Session& session, const EditTarget& target, const QString& text, std::optional<wq::ValueRange> range) {
    const wwiser::FieldValue current = target.value();
    if (edit_text(current) == text.trimmed()) {
        return false;
    }
    const auto shown = parse_value(current, text);
    const auto value = shown ? target.stored(*shown) : std::nullopt;
    if (!value) {
        session.log(wwiser::LogLevel::Warning,
                    tx(Text::FieldEditDoesntFitType).arg(target.name(), text, target.type_name()));
        return false;
    }
    if (const auto number = number_of(*shown); range && number && !range->contains(*number)) {
        session.log(wwiser::LogLevel::Warning,
                    tx(Text::FieldEditOutOfRange)
                        .arg(target.name(), text.trimmed(), QString::number(range->min, 'g', 7),
                             QString::number(range->max, 'g', 7)));
        return false;
    }
    const auto error = target.block ? session.set_block_value(target.field.field(), *target.block, *value)
                                    : session.set_field(target.field, *value);
    if (error) {
        session.log(wwiser::LogLevel::Warning, QStringLiteral("%1: %2").arg(target.name(), *error));
        return false;
    }
    warn_unknown_value(session, target, current, *value);
    return true;
}

wwiser::FieldRef find_value(const wwiser::Node& node, std::string_view name) {
    for (const auto& child : node.children()) {
        if (child->kind() == wwiser::NodeKind::Field) {
            const auto& field = static_cast<const wwiser::Field&>(*child);
            if (field.name() == name) {
                return field;
            }
            if (const auto part = field.find_part(name)) {
                return {field, *part};
            }
        }
        if (const auto found = find_value(*child, name)) {
            return found;
        }
    }
    return {};
}

}  // namespace wq::gui
