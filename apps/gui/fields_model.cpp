#include "fields_model.h"

#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <QBrush>

#include <vector>

namespace wq::gui {
namespace {

using wwiser::NodeKind;

// The rows of the parts of a field (bits) aren't nodes: their id is the
// field's address with the lowest bit set (nodes are aligned), their row
// the number of the part.
constexpr quintptr kPartTag = 1;

const wwiser::Field* as_field(const wwiser::Node& node) {
    return node.kind() == NodeKind::Field ? static_cast<const wwiser::Field*>(&node) : nullptr;
}

bool is_part_row(const QModelIndex& index) {
    return (index.internalId() & kPartTag) != 0;
}

// Offset of a node: its own, or the first one of a field inside it.
std::optional<std::size_t> node_offset(const wwiser::Node& node) {
    if (const auto* field = as_field(node)) {
        return field->offset();
    }
    if (node.kind() == NodeKind::Skip) {
        return static_cast<const wwiser::SkipNode&>(node).offset();
    }
    for (const auto& child : node.children()) {
        if (const auto offset = node_offset(*child)) {
            return offset;
        }
    }
    return std::nullopt;
}

QString value_text(const wwiser::FieldRef& field) {
    QString text = qs(wq::field_text(field));
    const auto name = wq::id_name(field);
    if (!name.empty()) {
        text += QStringLiteral("  ·  ") + qs(name);
    }
    return text;
}

}  // namespace

FieldsModel::FieldsModel(Session& session, QObject* parent) : QAbstractItemModel(parent), session_(session) {
    bind_ui_text(this, [this] {
        const int columns = columnCount({});
        if (columns > 0)
            emit headerDataChanged(Qt::Horizontal, 0, columns - 1);
    });
}

void FieldsModel::set_root(const wwiser::Node* root) {
    beginResetModel();
    root_ = root;
    rows_.clear();
    endResetModel();
}

void FieldsModel::refresh_rows(const QModelIndex& parent) {
    const int rows = rowCount(parent);
    if (rows == 0) {
        return;
    }
    emit dataChanged(index(0, 0, parent), index(rows - 1, ColumnCount - 1, parent));
}

void FieldsModel::refresh() {
    // values and marks of fields and their parts; rows stay as they are
    for (const auto& [node, row] : rows_) {
        if (node->kind() != NodeKind::Field) {
            continue;
        }
        const auto field_index = createIndex(row, 0, const_cast<wwiser::Node*>(node));
        emit dataChanged(field_index, createIndex(row, ColumnCount - 1, const_cast<wwiser::Node*>(node)));
        refresh_rows(field_index);
    }
    refresh_rows({});
}

const wwiser::Node* FieldsModel::node(const QModelIndex& index) const {
    if (!index.isValid() || is_part_row(index)) {
        return nullptr;
    }
    return reinterpret_cast<const wwiser::Node*>(index.internalId());
}

wwiser::FieldRef FieldsModel::value(const QModelIndex& index) const {
    if (!index.isValid()) {
        return {};
    }
    if (is_part_row(index)) {
        const auto* field = reinterpret_cast<const wwiser::Field*>(index.internalId() & ~kPartTag);
        return {*field, static_cast<std::size_t>(index.row())};
    }
    const auto* item = node(index);
    return item ? wwiser::FieldRef(as_field(*item)) : wwiser::FieldRef{};
}

const wwiser::Node& FieldsModel::parent_node(const QModelIndex& parent) const {
    return parent.isValid() ? *node(parent) : *root_;
}

int FieldsModel::row_of(const wwiser::Node& node) const {
    if (const auto it = rows_.find(&node); it != rows_.end()) {
        return it->second;
    }
    const auto& siblings = node.parent()->children();
    for (std::size_t i = 0; i < siblings.size(); ++i) {
        if (siblings[i] == &node) {
            rows_.emplace(&node, static_cast<int>(i));
            return static_cast<int>(i);
        }
    }
    return 0;
}

QModelIndex FieldsModel::index_of(const wwiser::Node* target) const {
    if (!root_ || !target || target == root_) {
        return {};
    }
    std::vector<const wwiser::Node*> chain;
    const wwiser::Node* up = target;
    for (; up && up != root_; up = up->parent()) {
        chain.push_back(up);
    }
    if (!up) {
        return {};  // not under the root
    }
    QModelIndex result;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        result = index(row_of(**it), 0, result);
    }
    return result;
}

QModelIndex FieldsModel::index(int row, int column, const QModelIndex& parent) const {
    if (!root_ || row < 0 || column < 0 || column >= ColumnCount || is_part_row(parent)) {
        return {};
    }
    const auto& owner = parent_node(parent);
    if (const auto* field = as_field(owner)) {
        if (row >= static_cast<int>(field->parts().size())) {
            return {};
        }
        return createIndex(row, column, reinterpret_cast<quintptr>(field) | kPartTag);
    }
    const auto& children = owner.children();
    if (row >= static_cast<int>(children.size())) {
        return {};
    }
    auto* child = children[static_cast<std::size_t>(row)];
    rows_.emplace(child, row);
    return createIndex(row, column, child);
}

QModelIndex FieldsModel::parent(const QModelIndex& child) const {
    if (!child.isValid()) {
        return {};
    }
    const wwiser::Node* up = nullptr;
    if (is_part_row(child)) {
        up = &value(child).field();
    } else if (const auto* item = node(child); item && item->parent() != root_) {
        up = item->parent();
    }
    if (!up || up == root_) {
        return {};
    }
    return createIndex(row_of(*up), 0, const_cast<wwiser::Node*>(up));
}

int FieldsModel::rowCount(const QModelIndex& parent) const {
    if (!root_ || parent.column() > 0 || is_part_row(parent)) {
        return 0;
    }
    const auto& owner = parent_node(parent);
    if (const auto* field = as_field(owner)) {
        return static_cast<int>(field->parts().size());
    }
    return static_cast<int>(owner.children().size());
}

int FieldsModel::columnCount(const QModelIndex&) const {
    return ColumnCount;
}

QVariant FieldsModel::display_part(const wwiser::FieldRef& part, int column) const {
    switch (column) {
        case Name: return qs(part.name());
        case Type: return qs(part.type_name());
        case Value: return value_text(part);
        default: return {};
    }
}

QVariant FieldsModel::display(const wwiser::Node& node, int column) const {
    const auto* field = as_field(node);
    switch (column) {
        case Name: {
            QString name = qs(node.name());
            if (node.kind() == NodeKind::Object) {
                if (const auto index = static_cast<const wwiser::Object&>(node).index()) {
                    name += QStringLiteral(" [%1]").arg(*index);
                }
            }
            return name.isEmpty() ? qs(node.tag()) : name;
        }
        case Type:
            if (field) {
                return qs(field->type_name());
            }
            if (node.kind() == NodeKind::List) {
                return tx(Text::FieldsList).arg(node.children().size());
            }
            return qs(node.tag());
        case Offset: {
            const auto offset = node_offset(node);
            return offset ? QStringLiteral("0x") + QString::number(*offset, 16).toUpper() : QString();
        }
        case Value:
            if (field) {
                return value_text(*field);
            }
            if (node.kind() == NodeKind::Object) {
                const auto& object = static_cast<const wwiser::Object&>(node);
                if (const auto* id = wwiser::Hierarchy::id_field(object)) {
                    return value_text(*id);
                }
            }
            if (node.kind() == NodeKind::Skip) {
                return tx(Text::FieldsBytesNotParsed).arg(static_cast<const wwiser::SkipNode&>(node).size());
            }
            if (node.kind() == NodeKind::Error) {
                return qs(static_cast<const wwiser::ErrorNode&>(node).message());
            }
            return {};
        default: return {};
    }
}

bool FieldsModel::modified(const QModelIndex& index) const {
    const auto field = value(index);
    return field && session_.workspace().field_change(field);
}

QVariant FieldsModel::foreground(const QModelIndex& index) const {
    const auto* item = node(index);
    if (item && (item->kind() == NodeKind::Error || item->kind() == NodeKind::Skip)) {
        return colors::error();
    }
    if (modified(index)) {
        return colors::modified();
    }
    if (index.column() == Type || index.column() == Offset) {
        return colors::muted();
    }
    if (index.column() == Name && item && item->kind() == NodeKind::Object) {
        return colors::action();
    }
    return {};
}

QVariant FieldsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const auto show = [&](int column) {
        return is_part_row(index) ? display_part(value(index), column) : display(*node(index), column);
    };
    switch (role) {
        case Qt::DisplayRole: return show(index.column());
        case Qt::ForegroundRole: return foreground(index);
        case Qt::BackgroundRole:
            if (index.column() == Value && modified(index)) {
                return QBrush(colors::modified_background());
            }
            return {};
        case Qt::FontRole: {
            if (index.column() == Offset || index.column() == Value) {
                QFont font = mono_font();
                if (index.column() == Value && modified(index)) {
                    font.setWeight(QFont::DemiBold);
                }
                return font;
            }
            return {};
        }
        case Qt::ToolTipRole: return index.column() == Value ? show(Value) : QVariant();
        default: return {};
    }
}

QVariant FieldsModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return {};
    }
    switch (section) {
        case Name: return tx(Text::FieldsNode);
        case Type: return tx(Text::CommonType);
        case Offset: return tx(Text::CommonOffset);
        case Value: return tx(Text::FieldsValue);
        default: return {};
    }
}

}  // namespace wq::gui
