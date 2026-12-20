#include "value_table.h"

#include "bus_picker.h"
#include "field_edit.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/field_path.h"
#include "core/node_text.h"
#include "core/object_params.h"
#include "core/prop_edit.h"

#include <wwiser/hierarchy.h>
#include <wwiser/value.h>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QScreen>
#include <QSignalBlocker>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <variant>

namespace wq::gui {
namespace {

class PropertyLineEdit final : public QLineEdit {
public:
    using QLineEdit::QLineEdit;

protected:
    void keyPressEvent(QKeyEvent* event) override {
        const bool enter = event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter;
        QLineEdit::keyPressEvent(event);
        if (enter) {
            event->accept();
        }
    }
};

class FullChoiceCombo final : public QComboBox {
public:
    using QComboBox::QComboBox;

    void showPopup() override {
        int wanted = width();
        for (int i = 0; i < count(); ++i) {
            wanted = std::max(wanted, fontMetrics().horizontalAdvance(itemText(i)) + 48);
        }
        view()->setTextElideMode(Qt::ElideNone);
        view()->setMinimumWidth(std::min(wanted, screen()->availableGeometry().width()));
        QComboBox::showPopup();
    }

    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

constexpr int kFieldRole = Qt::UserRole + 10;    // the field of a cell, as quintptr
constexpr int kSpecRole = Qt::UserRole + 11;     // its wq::ValueSpec, as quintptr; a number if none
constexpr int kBlockRole = Qt::UserRole + 12;    // its wq::BlockValue, as quintptr: the value is in the field's bytes
constexpr int kScalingRole = Qt::UserRole + 13;  // its wq::CurveScaling, as int: the Y of a curve point
constexpr int kPartRole = Qt::UserRole + 14;     // the part of the field the cell is, plus 1; 0: the field
constexpr int kMissingRole = Qt::UserRole + 15;  // its MissingProperty, as quintptr: a property the bank leaves out

const MissingProperty* missing_at(const QModelIndex& index) {
    return reinterpret_cast<const MissingProperty*>(index.data(kMissingRole).value<quintptr>());
}

// The object `id` of the bank at `bank_index` (matching `bank_file`), even if
// the bank has been reparsed into a new Root.
const wwiser::Object* live_object(const wq::Workspace& workspace, std::size_t bank_index, const std::string& bank_file,
                                  std::int64_t id) {
    const auto& banks = workspace.banks();
    if (bank_index >= banks.size() || !banks[bank_index].root || banks[bank_index].root->filename() != bank_file) {
        return nullptr;
    }
    return wq::hirc_object(*banks[bank_index].root, id);
}

bool can_add(const MissingProperty& missing) {
    if (!missing.object || !missing.info) {
        return false;
    }
    const auto& object = *missing.object;
    const auto* bundle = missing.part == MissingPart::Value ? wq::value_bundle(object) : wq::range_bundle(object);
    return bundle && wq::property_id(object, missing.info->name).has_value();
}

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

bool validate_missing(Session& session, const MissingProperty& missing, double value) {
    const wq::PropertyInfo& info = *missing.info;
    if (value == missing.fallback) {
        return false;
    }
    if (const auto range = missing_range(missing); range && !range->contains(value)) {
        session.log(wwiser::LogLevel::Warning,
                    tx(Text::FieldEditOutOfRange)
                        .arg(qs(info.name), QString::number(value, 'g', 7), QString::number(range->min, 'g', 7),
                             QString::number(range->max, 'g', 7)));
        return false;
    }
    return true;
}

bool apply_missing_now(Session& session, std::size_t bank_index, const std::string& bank_file, std::int64_t id,
                       const std::string& name, const wwiser::FieldValue& stored, const wwiser::FieldValue& none,
                       MissingPart part) {
    const wwiser::Object* object = live_object(session.workspace(), bank_index, bank_file, id);
    if (!object) {
        return false;
    }
    std::optional<QString> error;
    if (part == MissingPart::Value) {
        error = session.add_property(*object, name, stored);
    } else if (part == MissingPart::RangeMin) {
        error = session.add_property_range(*object, name, stored, none);
    } else {
        error = session.add_property_range(*object, name, none, stored);
    }
    return !error.has_value();
}

bool add_missing(Session& session, const MissingProperty& missing, double value, std::function<void()> on_fail = {}) {
    if (!validate_missing(session, missing, value)) {
        return false;
    }
    const auto bank_index = session.workspace().bank_index(missing.object->root());
    const auto id = wwiser::Hierarchy::id(*missing.object);
    if (!bank_index || !id) {
        return false;
    }
    const wq::PropertyInfo& info = *missing.info;
    const std::string bank_file = missing.object->root().filename();
    const auto stored = wq::property_value(info, value);
    const auto none = wq::property_value(info, 0);
    // The edit reparses the bank, so wait for the editor signal to return.
    QTimer::singleShot(
        0, &session,
        [&session, bank_index = *bank_index, bank_file, id = *id, name = std::string(info.name), stored, none,
         part = missing.part, on_fail = std::move(on_fail)] {
            if (!apply_missing_now(session, bank_index, bank_file, id, name, stored, none, part) && on_fail) {
                on_fail();
            }
        });
    return true;
}

std::optional<double> parse_missing_text(Session& session, const MissingProperty& missing, const QString& text) {
    if (text.trimmed() == QString::number(missing.fallback, 'g', 7)) {
        return std::nullopt;
    }
    bool ok = false;
    const double value = text.trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(value)) {
        session.log(wwiser::LogLevel::Warning,
                    tx(Text::FieldEditDoesntFitType)
                        .arg(qs(missing.info->name), text,
                             missing.info->stored_as_integer() ? QStringLiteral("s32") : QStringLiteral("f32")));
        return std::nullopt;
    }
    return validate_missing(session, missing, value) ? std::optional(value) : std::nullopt;
}

bool apply_missing_text(Session& session, const MissingProperty& missing, const QString& text) {
    const auto value = parse_missing_text(session, missing, text);
    return value && add_missing(session, missing, *value);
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

QComboBox* choice_editor(QWidget* parent, qlonglong current, const wq::ValueSpec& spec, const wwiser::FieldRef& field,
                         bool show_numbers) {
    auto* combo = new FullChoiceCombo(parent);
    const auto* part = field ? field.part() : nullptr;
    for (const auto& choice : spec.choices) {
        if (part && (choice.value < 0 || (choice.value & part->mask) != choice.value)) {
            continue;
        }
        const auto name = choice_name(choice);
        const auto label = show_numbers ? QStringLiteral("%1 (%2)").arg(name).arg(choice.value) : name;
        combo->addItem(label, qlonglong{choice.value});
    }
    if (combo->findData(current) < 0) {
        combo->addItem(QString::number(current), current);
    }
    combo->setCurrentIndex(combo->findData(current));
    return combo;
}

void populate_bus_picker(BusPicker& picker, const Session& session, const wwiser::FieldRef& field, wq::Editor editor,
                         qlonglong current) {
    const auto& workspace = session.workspace();
    picker.set_buses(workspace.hierarchy(), editor, wq::field_owner(field.field()), current,
                     named_id(workspace.names(), current));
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
            return open_list(choice_editor(parent, int_value(target), spec, target.field, true));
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
            return open_list(choice_editor(parent, static_cast<qlonglong>(missing.fallback), spec, {}, true));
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
        if (auto* line = qobject_cast<QLineEdit*>(editor)) {
            apply_missing_text(session_, missing, line->text());
        }
    }

    QWidget* bus_editor(QWidget* parent, const EditTarget& target, wq::Editor editor) const {
        const auto current = int_value(target);
        auto* picker = new BusPicker(parent);
        populate_bus_picker(*picker, session_, target.field, editor, current);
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

    // The list opened on the current value; a pick is written at once.
    QWidget* open_list(QComboBox* combo) const {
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

QWidget* compact_value_editor(Session& session, const wwiser::FieldRef& field, const wq::ValueSpec* spec,
                              std::optional<MissingProperty> missing, QWidget* parent) {
    const auto& edit = spec ? *spec : kNumber;
    const bool writable = field ? editable(field) && field.name() != "StreamType" : missing && can_add(*missing);
    if (!writable) {
        QString text;
        if (field) {
            text = value_text(field, spec);
        } else if (missing) {
            text = number_text(missing->fallback, spec);
        }
        auto* label = new QLabel(text, parent);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return label;
    }

    const auto commit = [&session, field, missing, range = edit.range](const QString& text) {
        return field ? apply_text(session, field, text, range) : apply_missing_text(session, *missing, text);
    };
    if (field && is_bus(edit.editor)) {
        auto* picker = new BusPicker(parent);
        const qlonglong current = wwiser::as_int(field.value()).value_or(0);
        const auto title = current ? named_id(session.workspace().names(), current) : tx(Text::BusPickerNone);
        picker->addItem(title, current);
        picker->setToolTip(title);
        QObject::connect(
            picker, &BusPicker::popup_opening, picker,
            [&session, picker, field, editor = edit.editor, current] {
                const auto title = picker->currentText();
                const auto icon = picker->itemIcon(0);
                const auto hint = picker->toolTip();
                populate_bus_picker(*picker, session, field, editor, current);
                picker->setItemText(0, title);
                picker->setItemIcon(0, icon);
                picker->setToolTip(hint);
            },
            Qt::SingleShotConnection);
        QObject::connect(picker, &BusPicker::popup_closed, picker, [picker, commit, current](bool picked) {
            const auto id = picker->bus();
            if (picked && id && *id != current) {
                QTimer::singleShot(0, picker, [picker, commit, id = *id] {
                    if (picker->isVisible()) {
                        commit(QString::number(id));
                    }
                });
            }
        });
        return picker;
    }
    if (edit.editor == wq::Editor::Flag) {
        auto* check = new QCheckBox(parent);
        const bool initial = field ? wwiser::as_int(field.value()).value_or(0) != 0 : missing->fallback != 0;
        check->setChecked(initial);
        QObject::connect(
            check, &QCheckBox::toggled, check,
            [&session, field, missing, range = edit.range, on = edit.flag_on, check = QPointer(check),
             initial](bool checked) {
                const auto revert = [check, initial] {
                    if (check) {
                        const QSignalBlocker blocker(check);
                        check->setChecked(initial);
                    }
                };
                if (field) {
                    if (!apply_text(session, field, QString::number(checked ? on : 0), range)) {
                        revert();
                    }
                } else if (!add_missing(session, *missing, checked ? static_cast<double>(on) : 0.0, revert)) {
                    revert();
                }
            });
        return check;
    }
    if (edit.editor == wq::Editor::Choice && !edit.choices.empty()) {
        const qlonglong value =
            field ? wwiser::as_int(field.value()).value_or(0) : static_cast<qlonglong>(missing->fallback);
        auto* combo = choice_editor(parent, value, edit, field, false);
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(6);
        combo->setToolTip(combo->currentText());
        QObject::connect(combo, &QComboBox::currentTextChanged, combo, &QWidget::setToolTip);
        QObject::connect(combo, &QComboBox::activated, combo,
                         [&session, field, missing, range = edit.range, combo = QPointer(combo), value] {
                             if (!combo) {
                                 return;
                             }
                             const auto chosen = combo->currentData().toLongLong();
                             if (chosen == value) {
                                 return;
                             }
                             const auto revert = [combo, value] {
                                 if (combo) {
                                     combo->setCurrentIndex(combo->findData(value));
                                 }
                             };
                             if (field) {
                                 if (!apply_text(session, field, QString::number(chosen), range)) {
                                     revert();
                                 }
                             } else if (!add_missing(session, *missing, static_cast<double>(chosen), revert)) {
                                 revert();
                             }
                         });
        return combo;
    }
    const auto current = field ? edit_text(field.value()) : QString::number(missing->fallback, 'g', 7);
    auto* line = new PropertyLineEdit(current, parent);
    line->setMinimumWidth(48);
    line->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    line->setToolTip(field ? field_meaning(field) : QString());
    const auto& root = field ? field.field().root() : missing->object->root();
    const auto bank = session.workspace().bank_index(root);
    const std::string bank_file = root.filename();
    std::weak_ptr<const wwiser::Root> owner;
    if (bank) {
        owner = session.workspace().banks()[*bank].root;
    }
    const std::optional<wq::FieldPath> field_path = field ? std::optional(wq::field_path_of(field)) : std::nullopt;
    const auto missing_id = missing && missing->object ? wwiser::Hierarchy::id(*missing->object) : std::nullopt;
    const auto missing_name = missing && missing->info ? std::string(missing->info->name) : std::string{};
    const auto missing_part = missing ? missing->part : MissingPart::Value;
    QObject::connect(
        line, &QLineEdit::editingFinished, line,
        [line, &session, bank, bank_file, owner, field, field_path, missing, missing_id, missing_name, missing_part,
         range = edit.range, current] {
            if (!line->isModified()) {
                return;
            }
            line->setModified(false);
            const QString text = line->text();
            const auto revert = [input = QPointer(line), text, current] {
                if (input && input->text() == text) {
                    input->setText(current);
                }
            };
            // Let Qt finish changing focus before the edit rebuilds the inspector.
            // Run missing-property edits directly inside this single tick.
            QTimer::singleShot(
                0, &session,
                [&session, bank, bank_file, owner, field, field_path, missing, missing_id, missing_name, missing_part,
                 range, text, revert] {
                    if (!bank) {
                        return;
                    }
                    const auto& banks = session.workspace().banks();
                    if (*bank >= banks.size() || !banks[*bank].root || banks[*bank].root->filename() != bank_file) {
                        return;
                    }
                    if (field) {
                        const auto pinned = owner.lock();
                        const wwiser::FieldRef target = pinned && session.workspace().bank_index(*pinned)
                                                            ? field
                                                            : wq::field_at(*banks[*bank].root, *field_path);
                        if (!target || !apply_text(session, target, text, range)) {
                            revert();
                        }
                        return;
                    }
                    if (!missing || !missing_id || !missing->info) {
                        return;
                    }
                    const wwiser::Object* object = live_object(session.workspace(), *bank, bank_file, *missing_id);
                    if (!object) {
                        return;
                    }
                    const MissingProperty live_missing{object, missing->info, missing->fallback, missing_part};
                    const auto parsed = parse_missing_text(session, live_missing, text);
                    if (!parsed) {
                        revert();
                        return;
                    }
                    const auto stored = wq::property_value(*missing->info, *parsed);
                    const auto none = wq::property_value(*missing->info, 0);
                    if (!apply_missing_now(session, *bank, bank_file, *missing_id, missing_name, stored, none,
                                           missing_part)) {
                        revert();
                    }
                });
        });
    return line;
}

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
            const Qt::CheckState before = checked ? Qt::Unchecked : Qt::Checked;
            const QPersistentModelIndex index(indexFromItem(row, column));
            const auto revert = [table = QPointer(this), index, before] {
                if (table && index.isValid()) {
                    const QSignalBlocker blocker(table);
                    table->model()->setData(index, before, Qt::CheckStateRole);
                }
            };
            if (!add_missing(session_, *missing, checked ? static_cast<double>(missing->info->edit.flag_on) : 0.0,
                             revert)) {
                revert();
            }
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
    const MissingProperty property{&object, &info, fallback, part};
    const bool value = part == MissingPart::Value;
    row->setForeground(column, colors::muted());
    if (!can_add(property)) {
        row->setText(column, number_text(fallback, &spec));
        row->setToolTip(column, tx(value ? Text::PropsNotInBankFixed : Text::PropsRangeNotInBankFixed));
        return;
    }
    QString tip = tx(value ? Text::PropsNotInBankDefault : Text::PropsRangeNotInBank);
    // The data first: setting the check box below calls toggle_flag().
    const MissingProperty& missing = missing_.emplace_back(property);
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
        mark_modified(*row, column);
    }
}

void ValueTable::mark_modified(QTreeWidgetItem& row, int column) {
    const QSignalBlocker block(row.treeWidget());
    row.setForeground(column, colors::modified());
    row.setBackground(column, colors::modified_background());
    QFont font = row.font(column);
    font.setWeight(QFont::DemiBold);
    row.setFont(column, font);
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
