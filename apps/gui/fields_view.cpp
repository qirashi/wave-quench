#include "fields_view.h"

#include "blocks.h"
#include "buttons.h"
#include "field_edit.h"
#include "fields_model.h"
#include "gui_text.h"
#include "inspector.h"
#include "layout_memory.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"
#include "icons/icons.h"

#include <wwiser/format.h>
#include <wwiser/hierarchy.h>
#include <wwiser/reader.h>
#include <wwiser/writer.h>

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>
#include <exception>
#include <optional>
#include <vector>

namespace wq::gui {
namespace {

constexpr std::size_t kHexLimit = 64;

// The names of the values of a numeric field, if it has a table of them.
const wwiser::LutFormatter* value_names(const wwiser::FieldRef& field) {
    const auto value = field.value();
    if (!std::holds_alternative<std::int64_t>(value) && !std::holds_alternative<std::uint64_t>(value)) {
        return nullptr;
    }
    const auto* format = field.formatter();
    return format ? format->lookup_table() : nullptr;
}

QString hex(std::span<const std::uint8_t> bytes) {
    QStringList parts;
    for (std::size_t i = 0; i < bytes.size() && i < kHexLimit; ++i) {
        parts << QStringLiteral("%1").arg(bytes[i], 2, 16, QLatin1Char('0')).toUpper();
    }
    if (bytes.size() > kHexLimit) {
        parts << QStringLiteral("…");
    }
    return parts.join(QLatin1Char(' '));
}

// A row of the tree: a node, or a part of a field.
struct Row {
    const wwiser::Node* node = nullptr;
    std::optional<std::size_t> part;

    friend bool operator==(const Row&, const Row&) = default;
};

// The rows in the order of the tree, depth first; the parts of a field after it.
void collect(const wwiser::Node& node, std::vector<Row>& out) {
    for (const auto& child : node.children()) {
        out.push_back({child, std::nullopt});
        if (const auto* field = as_field(child)) {
            for (std::size_t i = 0; i < field->parts().size(); ++i) {
                out.push_back({child, i});
            }
        }
        collect(*child, out);
    }
}

bool matches(const Row& row, const QString& text) {
    const auto* field = as_field(row.node);
    if (!field) {
        return qs(row.node->name()).contains(text, Qt::CaseInsensitive);
    }
    const auto value = row.part ? wwiser::FieldRef(*field, *row.part) : wwiser::FieldRef(*field);
    return qs(value.name()).contains(text, Qt::CaseInsensitive) || qs(wwiser::python_str(value.value())) == text ||
           qs(wq::id_name(value)).contains(text, Qt::CaseInsensitive);
}

}  // namespace

FieldsView::FieldsView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    model_ = new FieldsModel(session_, this);
    tree_ = new QTreeView(this);
    tree_->setModel(model_);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->header()->setStretchLastSection(true);
    tree_->setColumnWidth(FieldsModel::Name, 280);
    tree_->setColumnWidth(FieldsModel::Type, 80);
    tree_->setColumnWidth(FieldsModel::Offset, 80);
    remember_columns(tree_->header(), QStringLiteral("fields"));

    inspector_ = new Inspector(this);

    auto* center = new QWidget(this);
    auto* center_layout = new QVBoxLayout(center);
    center_layout->setContentsMargins(0, 0, 0, 0);
    center_layout->setSpacing(6);
    center_layout->addWidget(make_header());
    center_layout->addWidget(list_block(tree_, center));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* splitter = with_inspector(center, inspector_, this);
    splitter->setSizes({700, 320});
    remember_splitter(splitter, QStringLiteral("fields-inspector"));
    layout->addWidget(splitter);

    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this, &FieldsView::show_details);
    connect(model_, &QAbstractItemModel::modelReset, this, &FieldsView::show_details);
    show_details();
}

QWidget* FieldsView::make_header() {
    auto* bar = new QWidget(this);
    search_ = new QLineEdit(bar);
    localized(search_, Text::FieldsFindAFieldValueOrName, &QLineEdit::setPlaceholderText);
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);
    found_ = new QLabel(bar);
    found_->setObjectName(QStringLiteral("muted"));

    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addWidget(search_, 1);
    layout->addWidget(found_);
    layout->addWidget(unfold_button(tree_, bar));

    connect(search_, &QLineEdit::returnPressed, this, &FieldsView::find_next);
    connect(search_, &QLineEdit::textChanged, found_, &QLabel::clear);
    return bar;
}

void FieldsView::set_root(const wwiser::Node* root) {
    if (model_->root() != root) {
        model_->set_root(root);
        // The objects of a bank's chunks are a level below: open the chunks.
        if (root && root->kind() == wwiser::NodeKind::Root) {
            tree_->expandToDepth(0);
        }
    }
}

void FieldsView::refresh() {
    model_->refresh();
    show_details();
}

void FieldsView::select(const wwiser::Node* node) {
    const QModelIndex index = model_->index_of(node);
    if (index.isValid()) {
        tree_->setCurrentIndex(index);
        tree_->scrollTo(index, QAbstractItemView::PositionAtCenter);
    }
}

void FieldsView::find_next() {
    const QString text = search_->text().trimmed();
    if (text.isEmpty() || !model_->root()) {
        return;
    }
    std::vector<Row> rows;
    collect(*model_->root(), rows);
    const QModelIndex at = tree_->currentIndex();
    const auto value = model_->value(at);
    const Row current = value ? Row{&value.field(), value.part_index()} : Row{model_->node(at), std::nullopt};
    std::size_t start = 0;
    if (const auto it = std::ranges::find(rows, current); it != rows.end()) {
        start = static_cast<std::size_t>(it - rows.begin()) + 1;
    }
    for (std::size_t step = 0; step < rows.size(); ++step) {
        const Row& row = rows[(start + step) % rows.size()];
        if (matches(row, text)) {
            QModelIndex index = model_->index_of(row.node);
            if (row.part) {
                index = model_->index(static_cast<int>(*row.part), 0, index);
            }
            tree_->setCurrentIndex(index);
            tree_->scrollTo(index, QAbstractItemView::PositionAtCenter);
            found_->clear();
            return;
        }
    }
    found_->setText(tx(Text::FieldsNotFound));
}

void FieldsView::show_details() {
    inspector_->clear();
    const QModelIndex current = tree_->currentIndex();
    if (const auto field = model_->value(current)) {
        show_field(field);
    } else if (const auto* node = model_->node(current)) {
        show_node(*node);
    } else {
        inspector_->set_title(tx(Text::FieldsFields));
        inspector_->add_text(tx(Text::FieldsSelectAFieldToChangeIts));
    }
    inspector_->finish();
}

void FieldsView::show_node(const wwiser::Node& node) {
    inspector_->set_title(qs(node.name().empty() ? node.tag() : node.name()), qs(node.tag()));
    inspector_->add_section(tx(Text::FieldsNode));
    inspector_->add_row(tx(Text::FieldsChildren), QString::number(node.children().size()));
    if (node.kind() != wwiser::NodeKind::Object) {
        return;
    }
    const auto& object = static_cast<const wwiser::Object&>(node);
    if (const auto* id = wwiser::Hierarchy::id_field(object)) {
        inspector_->add_row(tx(Text::CommonID), qs(wwiser::python_str(id->value())), true);
        const auto name = wq::id_name(*id);
        if (!name.empty()) {
            inspector_->add_row(tx(Text::CommonName), qs(name));
        }
        if (&object != model_->root()) {
            auto* go = new QPushButton(object_icon(object), tx(Text::FieldsOpenObject));
            connect(go, &QPushButton::clicked, this, [this, &object] { emit navigate(&object); });
            inspector_->add_widget(go);
        }
    }
}

void FieldsView::add_hex(const wwiser::Field& field) {
    const auto& bank = field.root();
    const auto& reader = bank.reader();
    const std::size_t offset = std::min(field.offset(), reader.size());
    // one byte past the limit shows that there are more
    const std::size_t size = std::min({field.size(), reader.size() - offset, kHexLimit + 1});
    inspector_->add_section(tx(Text::FieldsBytes));
    try {
        inspector_->add_row(tx(Text::FieldsInTheFile), hex(reader.read(offset, size)), true);
    } catch (const std::exception& e) {
        inspector_->add_text(qs(e.what()), QStringLiteral("warning"));
    }
    if (session_.workspace().field_change(field) && field.type() != wwiser::FieldType::Gap) {
        try {
            const auto encoded = wwiser::encode_field(bank, field.type(), field.value());
            inspector_->add_row(tx(Text::FieldsToBeWritten), hex(encoded), true)
                ->setObjectName(QStringLiteral("warning"));
        } catch (const std::exception& e) {
            inspector_->add_text(qs(e.what()), QStringLiteral("warning"));
        }
    }
}

// The values the table names, to pick one; a value it doesn't name is typed
// in the field below.
QComboBox* FieldsView::value_list(const wwiser::FieldRef& field, const wwiser::LutFormatter& names) {
    auto* list = new QComboBox;
    for (const auto& entry : names.entries()) {
        list->addItem(QStringLiteral("%1 (%2)").arg(qs(entry.text)).arg(entry.key), QString::number(entry.key));
    }
    localized(list, Text::FieldsNotInTheList, &QComboBox::setPlaceholderText);
    list->setCurrentIndex(list->findData(edit_text(field.value())));
    connect(list, &QComboBox::activated, this,
            [this, field, list](int index) { apply_text(session_, field, list->itemData(index).toString()); });
    return list;
}

void FieldsView::show_field(const wwiser::FieldRef& field) {
    const auto& workspace = session_.workspace();
    const auto* change = workspace.field_change(field);
    inspector_->set_title(qs(field.name()), qs(field.type_name()));

    inspector_->add_section(tx(Text::FieldsField));
    const auto& stored = field.field();
    if (const auto* part = field.part()) {
        inspector_->add_row(tx(Text::FieldsPartOf), qs(stored.name()));
        inspector_->add_row(
            tx(Text::FieldsBits),
            QStringLiteral("(value >> %1) & 0x%2").arg(part->shift).arg(QString::number(part->mask, 16).toUpper()),
            true);
    } else {
        inspector_->add_row(
            tx(Text::CommonOffset),
            QStringLiteral("0x%1 (%2)").arg(QString::number(stored.offset(), 16).toUpper()).arg(stored.offset()), true);
        inspector_->add_row(tx(Text::CommonSize), tx(Text::FieldsBytesCount).arg(stored.size()));
    }
    inspector_->add_row(tx(Text::FieldsValue), qs(wq::field_text(field)), true);
    if (change) {
        inspector_->add_row(tx(Text::FieldsWas), qs(wwiser::python_str(change->original_value)), true)
            ->setObjectName(QStringLiteral("muted"));
    }
    const auto name = wq::id_name(field);
    if (!name.empty()) {
        inspector_->add_row(tx(Text::CommonName), qs(name));
    }
    if (stored.is_size()) {
        inspector_->add_text(tx(Text::FieldsSizeRecalculatedOnSaving));
    }

    if (editable(field)) {
        inspector_->add_section(tx(Text::FieldsChange));
        if (const auto* names = value_names(field)) {
            inspector_->add_widget(value_list(field, *names), true);
        }
        auto* editor = new QWidget;
        auto* input = new QLineEdit(edit_text(field.value()), editor);
        input->setFont(mono_font());
        auto* apply_button = localized(new QPushButton(editor), Text::FieldsApply);
        apply_button->setDefault(true);
        auto* reset_button =
            localized(new QPushButton(icons::get(QStringLiteral("undo")), QString(), editor), Text::FieldsReset);
        reset_button->setEnabled(change != nullptr);
        auto* row = new QHBoxLayout(editor);
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(input, 1);
        row->addWidget(apply_button);
        row->addWidget(reset_button);
        inspector_->add_widget(editor, true);

        const auto apply_input = [this, field, input] { apply_text(session_, field, input->text()); };
        connect(apply_button, &QPushButton::clicked, this, apply_input);
        connect(input, &QLineEdit::returnPressed, this, apply_input);
        connect(reset_button, &QPushButton::clicked, this, [this, field] {
            const auto& workspace = session_.workspace();
            if (const auto* found = workspace.field_change(field)) {
                session_.revert(static_cast<std::size_t>(found - workspace.changes().data()));
            }
        });
    }

    if (field.type() == wwiser::FieldType::Sid || field.type() == wwiser::FieldType::Tid) {
        const auto id = wwiser::as_int(field.value());
        const auto* object = id ? workspace.hierarchy().object(*id) : nullptr;
        if (object && object != stored.parent()) {
            auto* go = new QPushButton(object_icon(*object), tx(Text::CommonOpenNamed).arg(object_title(*object)));
            connect(go, &QPushButton::clicked, this, [this, object] { emit navigate(object); });
            inspector_->add_widget(go);
        }
    }
    if (!field.is_part()) {
        add_hex(stored);
    }
}

}  // namespace wq::gui
