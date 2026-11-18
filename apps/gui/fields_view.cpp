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

#include <wwiser/hierarchy.h>
#include <wwiser/reader.h>
#include <wwiser/writer.h>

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
#include <vector>

namespace wq::gui {
namespace {

constexpr std::size_t kHexLimit = 64;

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

// Nodes in the order of the tree, depth first.
void collect(const wwiser::Node& node, std::vector<const wwiser::Node*>& out) {
    for (const auto& child : node.children()) {
        out.push_back(child.get());
        collect(*child, out);
    }
}

bool matches(const wwiser::Node& node, const QString& text) {
    if (qs(node.name()).contains(text, Qt::CaseInsensitive)) {
        return true;
    }
    const auto* field = as_field(&node);
    if (!field) {
        return false;
    }
    return qs(wwiser::python_str(field->value())) == text ||
           qs(wq::id_name(*field)).contains(text, Qt::CaseInsensitive);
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
    search_->setPlaceholderText(tx(Text::FieldsFindAFieldValueOrName));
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
    std::vector<const wwiser::Node*> nodes;
    collect(*model_->root(), nodes);
    const auto* current = model_->node(tree_->currentIndex());
    std::size_t start = 0;
    if (const auto it = std::ranges::find(nodes, current); it != nodes.end()) {
        start = static_cast<std::size_t>(it - nodes.begin()) + 1;
    }
    for (std::size_t step = 0; step < nodes.size(); ++step) {
        const auto* node = nodes[(start + step) % nodes.size()];
        if (matches(*node, text)) {
            select(node);
            found_->clear();
            return;
        }
    }
    found_->setText(tx(Text::FieldsNotFound));
}

void FieldsView::show_details() {
    inspector_->clear();
    const auto* node = model_->node(tree_->currentIndex());
    if (!node) {
        inspector_->set_title(tx(Text::FieldsFields));
        inspector_->add_text(tx(Text::FieldsSelectAFieldToChangeIts));
        inspector_->finish();
        return;
    }
    if (auto* field = as_field(node)) {
        show_field(*field);
    } else {
        show_node(*node);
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
    if (!field.physical()) {
        return;
    }
    const auto& bank = field.root();
    const auto& reader = bank.reader();
    const std::size_t offset = std::min(*field.offset(), reader.size());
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
            inspector_->add_row(tx(Text::FieldsToBeWritten), hex(encoded), true)->setObjectName(QStringLiteral("warning"));
        } catch (const std::exception& e) {
            inspector_->add_text(qs(e.what()), QStringLiteral("warning"));
        }
    }
}

void FieldsView::show_field(wwiser::Field& field) {
    const auto& workspace = session_.workspace();
    const auto* change = workspace.field_change(field);
    inspector_->set_title(qs(field.name()), qs(field.type_name()));

    inspector_->add_section(tx(Text::FieldsField));
    if (field.physical()) {
        inspector_->add_row(tx(Text::CommonOffset), QStringLiteral("0x%1 (%2)")
                                                .arg(QString::number(*field.offset(), 16).toUpper())
                                                .arg(*field.offset()),
                            true);
        inspector_->add_row(tx(Text::CommonSize), tx(Text::FieldsBytesCount).arg(field.size()));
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
    if (field.is_size()) {
        inspector_->add_text(tx(Text::FieldsSizeRecalculatedOnSaving));
    }

    if (editable(field)) {
        inspector_->add_section(tx(Text::FieldsChange));
        auto* editor = new QWidget;
        auto* input = new QLineEdit(edit_text(field.value()), editor);
        input->setFont(mono_font());
        auto* apply_button = new QPushButton(tx(Text::FieldsApply), editor);
        apply_button->setDefault(true);
        auto* reset_button = new QPushButton(icons::get(QStringLiteral("undo")), tx(Text::FieldsReset), editor);
        reset_button->setEnabled(change != nullptr);
        auto* row = new QHBoxLayout(editor);
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(input, 1);
        row->addWidget(apply_button);
        row->addWidget(reset_button);
        inspector_->add_widget(editor, true);

        wwiser::Field* target = &field;
        const auto apply_input = [this, target, input] { apply_text(session_, *target, input->text()); };
        connect(apply_button, &QPushButton::clicked, this, apply_input);
        connect(input, &QLineEdit::returnPressed, this, apply_input);
        connect(reset_button, &QPushButton::clicked, this, [this, target] {
            const auto& changes = session_.workspace().changes();
            for (std::size_t i = 0; i < changes.size(); ++i) {
                if (changes[i].field == target) {
                    session_.revert(i);
                    return;
                }
            }
        });
    }

    if (field.type() == wwiser::FieldType::Sid || field.type() == wwiser::FieldType::Tid) {
        const auto id = wwiser::as_int(field.value());
        const auto* object = id ? workspace.hierarchy().object(*id) : nullptr;
        if (object && object != field.parent()) {
            auto* go = new QPushButton(object_icon(*object), tx(Text::CommonOpenNamed).arg(object_title(*object)));
            connect(go, &QPushButton::clicked, this, [this, object] { emit navigate(object); });
            inspector_->add_widget(go);
        }
    }
    add_hex(field);
}

}  // namespace wq::gui
