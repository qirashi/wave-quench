#pragma once

#include "core/block_value.h"
#include "core/property_table.h"
#include "core/rtpc.h"

#include <wwiser/node.h>
#include <wwiser/value.h>

#include <QString>

#include <optional>
#include <string_view>

// Editing a field of a bank from text: what may be edited, the text of its
// value and the value of a text. Used by the property editor and the fields view.

namespace wq::gui {

class Session;

// Tree nodes are never const objects (see wwiser/finder.h).
inline wwiser::Field* as_field(const wwiser::Node* node) {
    return node && node->kind() == wwiser::NodeKind::Field
               ? const_cast<wwiser::Field*>(static_cast<const wwiser::Field*>(node))
               : nullptr;
}

// A value the writer encodes: not a gap and not a size it computes. A part
// (bits) is set in the value of its field.
bool editable(const wwiser::FieldRef& field);

// What a cell edits: a field, or a value in the bytes of a gap field. The
// Y of a curve point is shown in the units of its property and stored in the
// curve's scale.
struct EditTarget {
    wwiser::FieldRef field;  // with a block: the gap field that has it
    std::optional<wq::BlockValue> block;
    wq::CurveScaling scaling = wq::CurveScaling::None;

    wwiser::FieldValue value() const;  // as shown
    // The stored value of a shown one; nullopt if the scale can't keep it.
    std::optional<wwiser::FieldValue> stored(const wwiser::FieldValue& shown) const;
    QString name() const;
    QString type_name() const;
    bool editable() const;
};

// The current value as an editor shows it.
QString edit_text(const wwiser::FieldValue& value);

// The text as a value of the same kind as the field's current one.
std::optional<wwiser::FieldValue> parse_value(const wwiser::FieldValue& current, const QString& input);

// Parses and sets the value; problems go to the log. True if it was set.
// A number outside `range` isn't set.
bool apply_text(Session& session, const EditTarget& target, const QString& text,
                std::optional<wq::ValueRange> range = std::nullopt);
inline bool apply_text(Session& session, const wwiser::FieldRef& field, const QString& text,
                       std::optional<wq::ValueRange> range = std::nullopt) {
    return apply_text(session, EditTarget{field}, text, range);
}

// The first field or part of a field of that name in the subtree, depth
// first; empty if none.
wwiser::FieldRef find_value(const wwiser::Node& node, std::string_view name);

}  // namespace wq::gui
