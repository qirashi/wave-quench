#include "value_table.h"

#include "field_edit.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"

#include <wwiser/hierarchy.h>
#include <wwiser/value.h>

#include <QComboBox>
#include <QHeaderView>
#include <QLineEdit>
#include <QStyledItemDelegate>
#include <QTimer>

#include <algorithm>
#include <optional>
#include <variant>
#include <vector>

namespace wq::gui {
namespace {

constexpr int kFieldRole = Qt::UserRole + 10;  // the field of a cell, as quintptr
constexpr int kInfoRole = Qt::UserRole + 11;   // its wq::PropertyInfo, as quintptr; none if not in the table

wwiser::Field* field_at(const QModelIndex& index) {
    return reinterpret_cast<wwiser::Field*>(index.data(kFieldRole).value<quintptr>());
}

const wq::PropertyInfo* info_at(const QModelIndex& index) {
    return reinterpret_cast<const wq::PropertyInfo*>(index.data(kInfoRole).value<quintptr>());
}

wq::ParamRef ref_at(const QModelIndex& index) {
    const wq::PropertyInfo* info = info_at(index);
    return info ? info->ref : wq::ParamRef::None;
}

std::optional<wq::ValueRange> range_at(const QModelIndex& index) {
    const wq::PropertyInfo* info = info_at(index);
    return info ? info->range : std::nullopt;
}

// The HIRC object a field is in.
const wwiser::Object* owner_object(const wwiser::Field& field) {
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

struct BusChoice {
    std::int64_t id = 0;
    QString title;
    QIcon icon;
};

// The loaded buses a field may refer to, by name; not the object itself
// (a bus isn't its own parent).
std::vector<BusChoice> bus_choices(const wwiser::Hierarchy& hierarchy, wq::ParamRef ref, const wwiser::Object* owner) {
    std::vector<BusChoice> choices;
    for (const wwiser::Object* object : hierarchy.objects()) {
        if (object == owner || !wwiser::Hierarchy::is_bus(*object) ||
            (ref == wq::ParamRef::AuxBus && object->name() != "CAkAuxBus")) {
            continue;
        }
        const auto id = wwiser::Hierarchy::id(*object);
        if (!id || std::ranges::find(choices, *id, &BusChoice::id) != choices.end()) {
            continue;
        }
        choices.push_back({*id, object_title(*object), object_icon(*object)});
    }
    // named first: "#123" says nothing
    std::ranges::sort(choices, [](const BusChoice& a, const BusChoice& b) {
        const bool a_named = !a.title.startsWith(QLatin1Char('#'));
        const bool b_named = !b.title.startsWith(QLatin1Char('#'));
        if (a_named != b_named) {
            return a_named;
        }
        return QString::compare(a.title, b.title, Qt::CaseInsensitive) < 0;
    });
    return choices;
}

// "bKillNewest", "bIsLanguageSpecific": a flag of one bit.
bool is_flag(const wwiser::Field& field) {
    const std::string_view name = field.name();
    const auto value = wwiser::as_int(field.value());
    return name.size() > 1 && name[0] == 'b' && name[1] >= 'A' && name[1] <= 'Z' && value &&
           (*value == 0 || *value == 1);
}

// A flag shown as a check box: yes or no.
bool checkable(const wwiser::Field& field) {
    return is_flag(field) && editable(field);
}

// Edits the field of a cell and writes it; the table is made again after it.
class FieldDelegate final : public QStyledItemDelegate {
public:
    FieldDelegate(Session& session, QObject* parent) : QStyledItemDelegate(parent), session_(session) {}

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const override {
        const wwiser::Field* field = field_at(index);
        if (!field || checkable(*field)) {
            return nullptr;
        }
        if (ref_at(index) != wq::ParamRef::None) {
            return bus_editor(parent, *field, ref_at(index));
        }
        auto* editor = new QLineEdit(parent);
        editor->setFont(mono_font());
        return editor;
    }

    void setEditorData(QWidget* editor, const QModelIndex& index) const override {
        if (auto* line = qobject_cast<QLineEdit*>(editor)) {
            line->setText(edit_text(field_at(index)->value()));
        }
    }

    void setModelData(QWidget* editor, QAbstractItemModel*, const QModelIndex& index) const override {
        if (auto* combo = qobject_cast<QComboBox*>(editor)) {
            apply_text(session_, *field_at(index), QString::number(combo->currentData().toLongLong()));
        } else if (auto* line = qobject_cast<QLineEdit*>(editor)) {
            apply_text(session_, *field_at(index), line->text(), range_at(index));
        }
    }

private:
    // The loaded buses, the current one chosen; a pick is written at once.
    QWidget* bus_editor(QWidget* parent, const wwiser::Field& field, wq::ParamRef ref) const {
        const qlonglong current = field.int_value();
        auto* combo = new QComboBox(parent);
        combo->addItem(QStringLiteral("— (0)"), qlonglong{0});
        const auto& workspace = session_.workspace();
        for (const auto& bus : bus_choices(workspace.hierarchy(), ref, owner_object(field))) {
            combo->addItem(bus.icon, bus.title, qlonglong{bus.id});
        }
        if (combo->findData(current) < 0) {
            combo->addItem(named_id(workspace.names(), current), current);  // not loaded
        }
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

QString field_meaning(const wwiser::Field& field) {
    if (const auto name = wq::id_name(field); !name.empty()) {
        return qs(name);
    }
    // "0x00 [Random]" -> "Random"
    const QString text = qs(wq::field_text(field));
    const auto open = text.indexOf(QLatin1Char('['));
    const auto close = text.lastIndexOf(QLatin1Char(']'));
    return open >= 0 && close > open ? text.mid(open + 1, close - open - 1) : QString();
}

QString value_text(const wwiser::Field& field) {
    if (is_flag(field)) {
        return tx(field.int_value() != 0 ? Text::CommonYes : Text::CommonNo);
    }
    if (const QString meaning = field_meaning(field); !meaning.isEmpty()) {
        return meaning;
    }
    if (const auto* number = std::get_if<double>(&field.value())) {
        return QString::number(*number, 'g', 7);
    }
    return edit_text(field.value());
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
    auto* field = reinterpret_cast<wwiser::Field*>(row->data(column, kFieldRole).value<quintptr>());
    const QVariant state = row->data(column, Qt::CheckStateRole);
    if (!field || !state.isValid() || !checkable(*field)) {
        return;
    }
    const bool checked = state.value<Qt::CheckState>() == Qt::Checked;
    if (checked != (field->int_value() != 0)) {
        apply_text(session_, *field, checked ? QStringLiteral("1") : QStringLiteral("0"));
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

void ValueTable::set_field(QTreeWidgetItem* row, int column, const wwiser::Field& field, const wq::PropertyInfo* info) {
    const wq::ParamRef ref = info ? info->ref : wq::ParamRef::None;
    QString tip = QStringLiteral("%1 = %2").arg(qs(field.name()), edit_text(field.value()));
    if (editable(field)) {
        row->setData(column, kFieldRole, QVariant::fromValue(reinterpret_cast<quintptr>(as_field(&field))));
    }
    if (checkable(field)) {
        row->setFlags(row->flags() | Qt::ItemIsUserCheckable);
        row->setCheckState(column, field.int_value() != 0 ? Qt::Checked : Qt::Unchecked);
        tip += QLatin1Char('\n') + tx(Text::ParamsClickToToggle);
    } else {
        row->setText(column, value_text(field));
        row->setFont(column, mono_font());
        if (editable(field)) {
            row->setData(column, kInfoRole, QVariant::fromValue(reinterpret_cast<quintptr>(info)));
            row->setFlags(row->flags() | Qt::ItemIsEditable);
            tip += QLatin1Char('\n') +
                   tx(ref == wq::ParamRef::None ? Text::ParamsDoubleClickToEdit : Text::ParamsDoubleClickToChooseBus);
            if (info && info->range) {
                tip += QLatin1Char('\n') +
                       tx(Text::ParamsAllowedRange)
                           .arg(QString::number(info->range->min, 'g', 7), QString::number(info->range->max, 'g', 7));
            }
        }
    }
    row->setToolTip(column, tip);
    if (session_.workspace().field_change(field)) {
        row->setForeground(column, colors::modified());
        if (checkable(field)) {  // a check box has no text to color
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
