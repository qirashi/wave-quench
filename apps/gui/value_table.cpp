#include "value_table.h"

#include "bus_picker.h"
#include "field_edit.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"
#include "core/object_params.h"
#include "core/prop_edit.h"

#include <wwiser/hierarchy.h>
#include <wwiser/value.h>

#include <QComboBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QPointer>
#include <QStyledItemDelegate>
#include <QTimer>

#include <limits>
#include <optional>
#include <variant>

namespace wq::gui {
namespace {

constexpr int kFieldRole = Qt::UserRole + 10;    // the field of a cell, as quintptr
constexpr int kSpecRole = Qt::UserRole + 11;     // its wq::ValueSpec, as quintptr; a number if none
constexpr int kBlockRole = Qt::UserRole + 12;    // its wq::BlockValue, as quintptr: the value is in the field's bytes
constexpr int kScalingRole = Qt::UserRole + 13;  // its wq::CurveScaling, as int: the Y of a curve point
constexpr int kPartRole = Qt::UserRole + 14;     // the part of the field the cell is, plus 1; 0: the field
constexpr int kMissingRole = Qt::UserRole + 15;  // its MissingProperty, as quintptr: a property the bank leaves out

const MissingProperty* missing_at(const QModelIndex& index) {
    return reinterpret_cast<const MissingProperty*>(index.data(kMissingRole).value<quintptr>());
}

// The object `id` of the loaded `bank`; nullptr if the bank is closed or
// parsed again.
const wwiser::Object* loaded_object(const wq::Workspace& workspace, const wwiser::Root* bank, std::int64_t id) {
    for (const auto& file : workspace.banks()) {
        if (file.root.get() != bank) {
            continue;
        }
        for (const auto* object : wwiser::hirc_items(*file.root)) {
            if (wwiser::Hierarchy::id(*object) == id) {
                return object;
            }
        }
    }
    return nullptr;
}

// The property added with `value` once the event that set it is over: the
// edit parses the bank again and builds the views anew, this table too.
// The values a missing cell allows: the property's range, or for a bound
// of the randomizer range an offset below or above the value, as far as
// the property's range is wide.
std::optional<wq::ValueRange> missing_range(const MissingProperty& missing) {
    const auto& range = missing.info->edit.range;
    if (missing.part == MissingPart::Value) {
        return range;
    }
    const double span = range ? range->max - range->min : std::numeric_limits<double>::infinity();
    return missing.part == MissingPart::RangeMin ? wq::ValueRange{-span, 0} : wq::ValueRange{0, span};
}

void add_missing(Session& session, const MissingProperty& missing, double value) {
    const wq::PropertyInfo& info = *missing.info;
    if (value == missing.fallback) {
        return;
    }
    if (const auto range = missing_range(missing); range && !range->contains(value)) {
        session.log(wwiser::LogLevel::Warning,
                    tx(Text::FieldEditOutOfRange)
                        .arg(qs(info.name), QString::number(value, 'g', 7), QString::number(range->min, 'g', 7),
                             QString::number(range->max, 'g', 7)));
        return;
    }
    const wwiser::Root* bank = &missing.object->root();
    const auto id = wwiser::Hierarchy::id(*missing.object).value_or(0);
    const auto stored = wq::property_value(info, value);
    const auto none = wq::property_value(info, 0);
    QTimer::singleShot(0, &session,
                       [&session, bank, id, name = std::string(info.name), stored, none, part = missing.part] {
                           const wwiser::Object* object = loaded_object(session.workspace(), bank, id);
                           if (!object) {
                               return;
                           }
                           // An error is logged.
                           if (part == MissingPart::Value) {
                               (void)session.add_property(*object, name, stored);
                           } else if (part == MissingPart::RangeMin) {
                               (void)session.add_property_range(*object, name, stored, none);
                           } else {
                               (void)session.add_property_range(*object, name, none, stored);
                           }
                       });
}

// The target of a cell from its roles; `data` gives the role's value.
template <typename Data>
EditTarget target_from(const Data& data) {
    EditTarget target;
    if (const auto* field = reinterpret_cast<const wwiser::Field*>(data(kFieldRole).template value<quintptr>())) {
        const int part = data(kPartRole).toInt();
        target.field =
            part > 0 ? wwiser::FieldRef(*field, static_cast<std::size_t>(part - 1)) : wwiser::FieldRef(*field);
    }
    if (const auto* at = reinterpret_cast<const wq::BlockValue*>(data(kBlockRole).template value<quintptr>())) {
        target.block = *at;
    }
    target.scaling = static_cast<wq::CurveScaling>(data(kScalingRole).toInt());
    return target;
}

EditTarget target_of(const QTreeWidgetItem& row, int column) {
    return target_from([&](int role) { return row.data(column, role); });
}

EditTarget target_at(const QModelIndex& index) {
    return target_from([&](int role) { return index.data(role); });
}

std::int64_t int_value(const EditTarget& target) {
    return wwiser::as_int(target.value()).value_or(0);
}

const wq::ValueSpec kNumber;

const wq::ValueSpec& spec_at(const QModelIndex& index) {
    const auto* spec = reinterpret_cast<const wq::ValueSpec*>(index.data(kSpecRole).value<quintptr>());
    return spec ? *spec : kNumber;
}

QString choice_name(const wq::Choice& choice) {
    return choice.label ? tx(*choice.label) : qs(choice.name);
}

bool is_bus(wq::Editor editor) {
    return editor == wq::Editor::Bus || editor == wq::Editor::AuxBus;
}

Text edit_hint(wq::Editor editor) {
    if (is_bus(editor)) {
        return Text::ParamsDoubleClickToChooseBus;
    }
    return editor == wq::Editor::Choice ? Text::ParamsDoubleClickToChoose : Text::ParamsDoubleClickToEdit;
}

// The HIRC object a field is in.
const wwiser::Object* owner_object(const wwiser::Node& field) {
    for (const wwiser::Node* node = field.parent(); node; node = node->parent()) {
        if (node->kind() == wwiser::NodeKind::Object) {
            const auto& object = static_cast<const wwiser::Object&>(*node);
            if (wwiser::Hierarchy::id(object)) {
                return &object;
            }
        }
    }
    return nullptr;
}

// A flag of the bank shown as a check box: yes or no.
bool checkable(const EditTarget& target, const wq::ValueSpec& spec) {
    return spec.editor == wq::Editor::Flag && target.editable();
}

// Edits the field of a cell and writes it; the table is made again after it.
class FieldDelegate final : public QStyledItemDelegate {
public:
    FieldDelegate(Session& session, QObject* parent) : QStyledItemDelegate(parent), session_(session) {}

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const override {
        if (const MissingProperty* missing = missing_at(index)) {
            return missing_editor(parent, *missing);
        }
        const EditTarget target = target_at(index);
        const wq::ValueSpec& spec = spec_at(index);
        if (!target.field || checkable(target, spec)) {
            return nullptr;
        }
        if (is_bus(spec.editor)) {
            return bus_editor(parent, target, spec.editor);
        }
        if (spec.editor == wq::Editor::Choice) {
            return choice_editor(parent, target, spec);
        }
        auto* editor = new QLineEdit(parent);
        editor->setFont(mono_font());
        return editor;
    }

    void setEditorData(QWidget* editor, const QModelIndex& index) const override {
        if (auto* line = qobject_cast<QLineEdit*>(editor)) {
            const MissingProperty* missing = missing_at(index);
            line->setText(missing ? QString::number(missing->fallback, 'g', 7) : edit_text(target_at(index).value()));
        }
    }

    void setModelData(QWidget* editor, QAbstractItemModel*, const QModelIndex& index) const override {
        if (const MissingProperty* missing = missing_at(index)) {
            set_missing(editor, *missing);
        } else if (auto* picker = qobject_cast<BusPicker*>(editor)) {
            if (const auto bus = picker->bus()) {
                apply_text(session_, target_at(index), QString::number(*bus));
            }
        } else if (auto* combo = qobject_cast<QComboBox*>(editor)) {
            apply_text(session_, target_at(index), QString::number(combo->currentData().toLongLong()));
        } else if (auto* line = qobject_cast<QLineEdit*>(editor)) {
            apply_text(session_, target_at(index), line->text(), spec_at(index).range);
        }
    }

    bool eventFilter(QObject* editor, QEvent* event) override {
        // The popup takes focus and reports when the edit is finished.
        return qobject_cast<BusPicker*>(editor) ? false : QStyledItemDelegate::eventFilter(editor, event);
    }

private:
    // A flag is set by its check box.
    QWidget* missing_editor(QWidget* parent, const MissingProperty& missing) const {
        const wq::ValueSpec& spec = missing.info->edit;
        if (spec.editor == wq::Editor::Flag) {
            return nullptr;
        }
        if (spec.editor == wq::Editor::Choice) {
            return choice_editor(parent, static_cast<qlonglong>(missing.fallback), spec);
        }
        auto* editor = new QLineEdit(parent);
        editor->setFont(mono_font());
        return editor;
    }

    void set_missing(QWidget* editor, const MissingProperty& missing) const {
        if (auto* combo = qobject_cast<QComboBox*>(editor)) {
            add_missing(session_, missing, static_cast<double>(combo->currentData().toLongLong()));
            return;
        }
        auto* line = qobject_cast<QLineEdit*>(editor);
        if (!line || line->text().trimmed() == QString::number(missing.fallback, 'g', 7)) {
            return;
        }
        bool ok = false;
        const double value = line->text().trimmed().toDouble(&ok);
        if (!ok) {
            session_.log(wwiser::LogLevel::Warning,
                         tx(Text::FieldEditDoesntFitType)
                             .arg(qs(missing.info->name), line->text(),
                                  missing.info->stored_as_integer() ? QStringLiteral("s32") : QStringLiteral("f32")));
            return;
        }
        add_missing(session_, missing, value);
    }

    QWidget* bus_editor(QWidget* parent, const EditTarget& target, wq::Editor editor) const {
        const auto current = int_value(target);
        const auto& workspace = session_.workspace();
        auto* picker = new BusPicker(parent);
        picker->set_buses(workspace.hierarchy(), editor, owner_object(target.field.field()), current,
                          named_id(workspace.names(), current));
        auto* self = const_cast<FieldDelegate*>(this);
        connect(
            picker, &BusPicker::popup_closed, self,
            [delegate = QPointer(self), picker = QPointer(picker)](bool picked) {
                if (delegate && picker && picked) {
                    emit delegate->commitData(picker);
                }
                if (delegate && picker) {
                    emit delegate->closeEditor(picker);
                }
            },
            Qt::QueuedConnection);
        QTimer::singleShot(0, picker, &BusPicker::showPopup);
        return picker;
    }

    // The named values, the current one chosen; a value without a name stays
    // in the list as its number.
    QWidget* choice_editor(QWidget* parent, const EditTarget& target, const wq::ValueSpec& spec) const {
        auto* combo = new QComboBox(parent);
        const auto current = int_value(target);
        const auto* part = target.field.part();
        for (const wq::Choice& choice : spec.choices) {
            if (part && (choice.value < 0 || (choice.value & part->mask) != choice.value)) {
                continue;
            }
            combo->addItem(QStringLiteral("%1 (%2)").arg(choice_name(choice)).arg(choice.value),
                           qlonglong{choice.value});
        }
        if (combo->findData(current) < 0) {
            combo->addItem(QString::number(current), qlonglong{current});
        }
        return open_list(combo, current);
    }

    QWidget* choice_editor(QWidget* parent, qlonglong current, const wq::ValueSpec& spec) const {
        auto* combo = new QComboBox(parent);
        for (const wq::Choice& choice : spec.choices) {
            combo->addItem(QStringLiteral("%1 (%2)").arg(choice_name(choice)).arg(choice.value),
                           qlonglong{choice.value});
        }
        if (combo->findData(current) < 0) {
            combo->addItem(QString::number(current), current);
        }
        return open_list(combo, current);
    }

    // The list opened on the current value; a pick is written at once.
    QWidget* open_list(QComboBox* combo, qlonglong current) const {
        combo->setCurrentIndex(combo->findData(current));
        auto* self = const_cast<FieldDelegate*>(this);
        connect(combo, &QComboBox::activated, self, [self, combo] {
            emit self->commitData(combo);
            emit self->closeEditor(combo);
        });
        QTimer::singleShot(0, combo, &QComboBox::showPopup);
        return combo;
    }

    Session& session_;
};

}  // namespace

QString field_meaning(const wwiser::FieldRef& field) {
    if (const auto name = wq::id_name(field); !name.empty()) {
        return qs(name);
    }
    // "0x00 [Random]" -> "Random"
    const QString text = qs(wq::field_text(field));
    const auto open = text.indexOf(QLatin1Char('['));
    const auto close = text.lastIndexOf(QLatin1Char(']'));
    return open >= 0 && close > open ? text.mid(open + 1, close - open - 1) : QString();
}

namespace {

// "yes" or "no" of a flag, the name of a named value.
std::optional<QString> named_value(double value, const wq::ValueSpec* spec) {
    if (spec && spec->editor == wq::Editor::Flag) {
        return tx(value != 0 ? Text::CommonYes : Text::CommonNo);
    }
    if (spec && spec->editor == wq::Editor::Choice) {
        if (const wq::Choice* choice = spec->choice(static_cast<std::int64_t>(value))) {
            return choice_name(*choice);
        }
    }
    return std::nullopt;
}

}  // namespace

QString number_text(double value, const wq::ValueSpec* spec) {
    return named_value(value, spec).value_or(QString::number(value, 'g', 7));
}

QString value_text(const wwiser::FieldRef& field, const wq::ValueSpec* spec) {
    if (const auto number = wwiser::as_number(field.value())) {
        if (auto named = named_value(*number, spec)) {
            return *named;
        }
    }
    if (const QString meaning = field_meaning(field); !meaning.isEmpty()) {
        return meaning;
    }
    const wwiser::FieldValue value = field.value();
    if (const auto* number = std::get_if<double>(&value)) {
        return QString::number(*number, 'g', 7);
    }
    return edit_text(value);
}

ValueTable::ValueTable(Session& session, const QStringList& headers, const QString& columns, QWidget* parent)
    : QTreeWidget(parent), session_(session) {
    setHeaderLabels(headers);
    setUniformRowHeights(true);
    setRootIsDecorated(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    setItemDelegate(new FieldDelegate(session_, this));
    header()->setStretchLastSection(true);
    setColumnWidth(0, 260);
    setColumnWidth(1, 200);
    for (int column = 2; column < headers.size(); ++column) {
        setColumnWidth(column, 120);
    }
    remember_columns(header(), columns);
    connect(this, &QTreeWidget::itemChanged, this, &ValueTable::toggle_flag);
}

// A click on the check box of a flag writes it; setting the box from the
// bank changes nothing.
void ValueTable::toggle_flag(QTreeWidgetItem* row, int column) {
    if (const auto* missing =
            reinterpret_cast<const MissingProperty*>(row->data(column, kMissingRole).value<quintptr>())) {
        const QVariant state = row->data(column, Qt::CheckStateRole);
        if (state.isValid() && missing->info->edit.editor == wq::Editor::Flag) {
            const bool checked = state.value<Qt::CheckState>() == Qt::Checked;
            add_missing(session_, *missing, checked ? static_cast<double>(missing->info->edit.flag_on) : 0.0);
        }
        return;
    }
    const EditTarget target = target_of(*row, column);
    const auto* spec = reinterpret_cast<const wq::ValueSpec*>(row->data(column, kSpecRole).value<quintptr>());
    const QVariant state = row->data(column, Qt::CheckStateRole);
    if (!target.field || !spec || !state.isValid() || !checkable(target, *spec)) {
        return;
    }
    const bool checked = state.value<Qt::CheckState>() == Qt::Checked;
    if (checked != (int_value(target) != 0)) {
        apply_text(session_, target, checked ? QString::number(spec->flag_on) : QStringLiteral("0"));
    }
}

QTreeWidgetItem* ValueTable::add_group(const QString& title) {
    auto* group = new QTreeWidgetItem(this, {title});
    group->setFlags(Qt::ItemIsEnabled);
    QFont font = group->font(0);
    font.setBold(true);
    group->setFont(0, font);
    return group;
}

QTreeWidgetItem* ValueTable::add_row(QTreeWidgetItem* parent, const QString& name, const QString& tooltip) {
    auto* row = parent ? new QTreeWidgetItem(parent, {name}) : new QTreeWidgetItem(this, {name});
    row->setToolTip(0, tooltip);
    row->setForeground(0, colors::muted());
    return row;
}

void ValueTable::set_field(QTreeWidgetItem* row, int column, const wwiser::FieldRef& field, const wq::ValueSpec* spec) {
    set_value(row, column, field, nullptr, wq::CurveScaling::None, spec);
}

void ValueTable::set_block_value(QTreeWidgetItem* row, int column, const wwiser::Field& field, const wq::BlockValue& at,
                                 const wq::ValueSpec* spec) {
    set_value(row, column, field, &blocks_.emplace_back(at), wq::CurveScaling::None, spec);
}

void ValueTable::set_curve_y(QTreeWidgetItem* row, int column, const wwiser::Field& field, wq::CurveScaling scaling,
                             const wq::ValueSpec* spec) {
    set_value(row, column, field, nullptr, scaling, spec);
}

void ValueTable::set_missing_property(QTreeWidgetItem* row, int column, const wwiser::Object& object,
                                      const wq::PropertyInfo& info, double fallback, MissingPart part) {
    const wq::ValueSpec& spec = info.edit;
    const bool value = part == MissingPart::Value;
    row->setForeground(column, colors::muted());
    if (!(value ? wq::value_bundle(object) : wq::range_bundle(object)) || !wq::property_id(object, info.name)) {
        row->setText(column, number_text(fallback, &spec));
        row->setToolTip(column, tx(value ? Text::PropsNotInBankFixed : Text::PropsRangeNotInBankFixed));
        return;
    }
    QString tip = tx(value ? Text::PropsNotInBankDefault : Text::PropsRangeNotInBank);
    // The data first: setting the check box below calls toggle_flag().
    const MissingProperty& missing = missing_.emplace_back(MissingProperty{&object, &info, fallback, part});
    row->setData(column, kMissingRole, QVariant::fromValue(reinterpret_cast<quintptr>(&missing)));
    if (spec.editor == wq::Editor::Flag) {
        row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
        row->setCheckState(column, fallback != 0 ? Qt::Checked : Qt::Unchecked);
        tip += QLatin1Char('\n') + tx(Text::ParamsClickToToggle);
    } else {
        row->setText(column, number_text(fallback, &spec));
        row->setFont(column, mono_font());
        row->setFlags(row->flags() | Qt::ItemIsEditable);
        tip += QLatin1Char('\n') + tx(edit_hint(spec.editor));
        if (const auto range = missing_range(missing)) {
            tip +=
                QLatin1Char('\n') + tx(Text::ParamsAllowedRange)
                                        .arg(QString::number(range->min, 'g', 7), QString::number(range->max, 'g', 7));
        }
    }
    row->setToolTip(column, tip);
}

const wq::ValueSpec* ValueTable::keep_spec(const wq::ValueSpec& spec) {
    return &specs_.emplace_back(spec);
}

void ValueTable::set_value(QTreeWidgetItem* row, int column, const wwiser::FieldRef& field, const wq::BlockValue* at,
                           wq::CurveScaling scaling, const wq::ValueSpec* spec) {
    const wq::ValueSpec& edit = spec ? *spec : kNumber;
    const EditTarget target{field, at ? std::optional(*at) : std::nullopt, scaling};
    const bool converted = at || scaling != wq::CurveScaling::None;  // the field's own text isn't the value
    const wwiser::FieldValue value = target.value();
    QString tip = QStringLiteral("%1 = %2").arg(target.name(), edit_text(value));
    if (target.editable()) {
        row->setData(column, kFieldRole, QVariant::fromValue(reinterpret_cast<quintptr>(&field.field())));
        row->setData(column, kPartRole, static_cast<int>(field.part_index().value_or(-1) + 1));
        row->setData(column, kSpecRole, QVariant::fromValue(reinterpret_cast<quintptr>(spec)));
        row->setData(column, kBlockRole, QVariant::fromValue(reinterpret_cast<quintptr>(at)));
        row->setData(column, kScalingRole, static_cast<int>(scaling));
    }
    if (checkable(target, edit)) {
        row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
        row->setCheckState(column, int_value(target) != 0 ? Qt::Checked : Qt::Unchecked);
        tip += QLatin1Char('\n') + tx(Text::ParamsClickToToggle);
    } else {
        const auto number = wwiser::as_number(value);
        row->setText(column, converted && number ? number_text(*number, spec) : value_text(field, spec));
        row->setFont(column, mono_font());
        if (target.editable()) {
            row->setFlags(row->flags() | Qt::ItemIsEditable);
            tip += QLatin1Char('\n') + tx(edit_hint(edit.editor));
            if (edit.range) {
                tip += QLatin1Char('\n') +
                       tx(Text::ParamsAllowedRange)
                           .arg(QString::number(edit.range->min, 'g', 7), QString::number(edit.range->max, 'g', 7));
            }
        }
    }
    row->setToolTip(column, tip);
    const auto& workspace = session_.workspace();
    if (at ? workspace.block_change(field.field(), at->offset) : workspace.field_change(field)) {
        row->setForeground(column, colors::modified());
        if (checkable(target, edit)) {  // a check box has no text to color
            QColor tint = colors::modified();
            tint.setAlpha(60);
            row->setBackground(column, tint);
        }
    }
}

void ValueTable::set_text(QTreeWidgetItem* row, int column, const QString& text, bool muted) {
    row->setText(column, text);
    if (muted) {
        row->setForeground(column, colors::muted());
    }
}

void ValueTable::finish() {
    for (int i = 0; i < topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = topLevelItem(i);
        if (item->childCount() > 0) {
            item->setFirstColumnSpanned(true);
            item->setExpanded(true);
        }
    }
}

}  // namespace wq::gui
