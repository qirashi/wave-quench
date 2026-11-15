#include "value_table.h"

#include "field_edit.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"

#include <wwiser/value.h>

#include <QHeaderView>
#include <QLineEdit>
#include <QStyledItemDelegate>

#include <variant>

namespace wq::gui {
namespace {

constexpr int kFieldRole = Qt::UserRole + 10;  // the field of a cell, as quintptr

wwiser::Field* field_at(const QModelIndex& index) {
    return reinterpret_cast<wwiser::Field*>(index.data(kFieldRole).value<quintptr>());
}

// "bKillNewest", "bIsLanguageSpecific": a flag of one bit.
bool is_flag(const wwiser::Field& field) {
    const std::string_view name = field.name();
    const auto value = wwiser::as_int(field.value());
    return name.size() > 1 && name[0] == 'b' && name[1] >= 'A' && name[1] <= 'Z' && value &&
           (*value == 0 || *value == 1);
}

// Edits the field of a cell and writes it; the table is made again after it.
class FieldDelegate final : public QStyledItemDelegate {
public:
    FieldDelegate(Session& session, QObject* parent) : QStyledItemDelegate(parent), session_(session) {}

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const override {
        if (!field_at(index)) {
            return nullptr;
        }
        auto* editor = new QLineEdit(parent);
        editor->setFont(mono_font());
        return editor;
    }

    void setEditorData(QWidget* editor, const QModelIndex& index) const override {
        static_cast<QLineEdit*>(editor)->setText(edit_text(field_at(index)->value()));
    }

    void setModelData(QWidget* editor, QAbstractItemModel*, const QModelIndex& index) const override {
        apply_text(session_, *field_at(index), static_cast<QLineEdit*>(editor)->text());
    }

private:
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

void ValueTable::set_field(QTreeWidgetItem* row, int column, const wwiser::Field& field) {
    auto* target = as_field(&field);
    row->setText(column, value_text(field));
    row->setFont(column, mono_font());
    const bool can_edit = editable(field);
    QString tip = QStringLiteral("%1 = %2").arg(qs(field.name()), edit_text(field.value()));
    if (can_edit) {
        row->setData(column, kFieldRole, QVariant::fromValue(reinterpret_cast<quintptr>(target)));
        row->setFlags(row->flags() | Qt::ItemIsEditable);
        tip += QLatin1Char('\n') + tx(Text::ParamsDoubleClickToEdit);
    }
    row->setToolTip(column, tip);
    if (session_.workspace().field_change(field)) {
        row->setForeground(column, colors::modified());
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
