#pragma once

#include "core/block_value.h"
#include "core/property_table.h"
#include "core/rtpc.h"
#include "core/value_spec.h"

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <QIcon>
#include <QStringList>
#include <QTreeWidget>

#include <cstdint>
#include <deque>
#include <vector>

// A table of values under group titles, as FMOD shows the properties of a
// sound: the name, then values in columns. A cell with a field of the bank
// is edited in place (double click or F2; a flag by its check box, a bus
// from the loaded ones) and written through the session; the others are text.

namespace wq::gui {

class Session;

// What a cell of a property the bank leaves out adds: the value, or a bound
// of the randomizer range (an offset from the value, 0 none).
enum class MissingPart : std::uint8_t { Value, RangeMin, RangeMax };

// A cell of a property the bank leaves out (ValueTable::set_missing_property).
struct MissingProperty {
    const wwiser::Object* object = nullptr;
    const wq::PropertyInfo* info = nullptr;
    double fallback = 0;
    MissingPart part = MissingPart::Value;
};

class ValueTable final : public QTreeWidget {
    Q_OBJECT

public:
    // `columns` names the place where the user's column widths are kept.
    ValueTable(Session& session, const QStringList& headers, const QString& columns, QWidget* parent = nullptr);

    QTreeWidgetItem* add_group(const QString& title);
    QTreeWidgetItem* add_row(QTreeWidgetItem* parent, const QString& name, const QString& tooltip = {});
    // The value of the field, its meaning when it has one; edited in place
    // when it is stored in the bank. `spec`: how, from the table that
    // describes the value (a flag, a named value, a bus, the range of a
    // number); a number if none. It must outlive the table.
    void set_field(QTreeWidgetItem* row, int column, const wwiser::FieldRef& field,
                   const wq::ValueSpec* spec = nullptr);  // a field or a bit of one
    // A value in the bytes of a gap field (a plugin block kept as bytes).
    void set_block_value(QTreeWidgetItem* row, int column, const wwiser::Field& field, const wq::BlockValue& at,
                         const wq::ValueSpec* spec = nullptr);
    // The Y of a curve point: shown in the units of its property, stored in
    // the curve's scale.
    void set_curve_y(QTreeWidgetItem* row, int column, const wwiser::Field& field, wq::CurveScaling scaling,
                     const wq::ValueSpec* spec = nullptr);
    // A property of `object` the bank leaves out: its default, muted. An
    // edit adds it to the bank (Session::add_property) once the editor is
    // closed, as the bank is parsed again. Not edited where the bank keeps
    // no bundle of values (wq::value_bundle). A bound of a range the bank
    // leaves out (`part`) is 0 and adds the range (Session::add_property_range).
    void set_missing_property(QTreeWidgetItem* row, int column, const wwiser::Object& object,
                              const wq::PropertyInfo& info, double fallback, MissingPart part = MissingPart::Value);
    // A spec made for one cell, kept as long as the table.
    const wq::ValueSpec* keep_spec(const wq::ValueSpec& spec);
    void set_text(QTreeWidgetItem* row, int column, const QString& text, bool muted = false);
    void finish();  // groups unfolded, group titles across the row

private:
    void set_value(QTreeWidgetItem* row, int column, const wwiser::FieldRef& field, const wq::BlockValue* at,
                   wq::CurveScaling scaling, const wq::ValueSpec* spec);
    void toggle_flag(QTreeWidgetItem* row, int column);

    Session& session_;
    std::deque<wq::BlockValue> blocks_;  // of the cells; a deque keeps them in place
    std::deque<wq::ValueSpec> specs_;    // the same
    std::deque<MissingProperty> missing_;
};

// The name of an id or the meaning of an enum ("Random" of "0x00 [Random]");
// empty if the value has none.
QString field_meaning(const wwiser::FieldRef& field);

// The value of a field as the tables show it: "yes" or "no" for a flag, the
// name of a named value, the meaning when it has one, else the number
// without ".0".
QString value_text(const wwiser::FieldRef& field, const wq::ValueSpec* spec = nullptr);

// A number as the tables show it, by its spec as value_text().
QString number_text(double value, const wq::ValueSpec* spec = nullptr);

struct BusChoice {
    std::int64_t id = 0;
    QString title;
    QIcon icon;
};

// The loaded buses a field may refer to (`editor`: Bus or AuxBus), named
// ones first; not `owner` (a bus isn't its own parent).
std::vector<BusChoice> bus_choices(const wwiser::Hierarchy& hierarchy, wq::Editor editor,
                                   const wwiser::Object* owner = nullptr);

}  // namespace wq::gui
