#include "tree_view.hpp"

#include "blocks.hpp"
#include "icons.hpp"
#include "inspector.hpp"
#include "qt_text.hpp"
#include "session.hpp"
#include "style.hpp"
#include "tree_model.hpp"

#include "core/node_text.hpp"

#include <wwiser/reader.hpp>
#include <wwiser/writer.hpp>

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTreeView>
#include <QVBoxLayout>

#include <exception>
#include <vector>

namespace wwgui {
namespace {

constexpr std::size_t kHexLimit = 64;

wwiser::Field* as_field(const wwiser::Node* node) {
    // tree nodes are never const objects (see wwiser/finder.hpp)
    return node && node->kind() == wwiser::NodeKind::Field
               ? const_cast<wwiser::Field*>(static_cast<const wwiser::Field*>(node))
               : nullptr;
}

bool editable(const wwiser::Field& field) {
    return field.physical() && field.type() != wwiser::FieldType::Gap;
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

// The text as a value of the same kind as the field's current one.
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

// The current value as the editor shows it.
QString edit_text(const wwiser::FieldValue& value) {
    if (const auto* tag = std::get_if<wwiser::FourCC>(&value)) {
        return QString::fromLatin1(reinterpret_cast<const char*>(tag->bytes.data()), 4);
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
        return qs(*text);
    }
    return qs(wwiser::python_str(value));
}

// Nodes of a bank in the order of the tree, depth first.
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
           qs(wwtools::id_name(*field)).contains(text, Qt::CaseInsensitive);
}

QString bank_label(const wwtools::BankFile& bank) {
    const auto relative = bank.input.file.lexically_relative(bank.input.base);
    return qs(relative.empty() ? bank.input.file.filename() : relative);
}

}  // namespace

TreeView::TreeView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    model_ = new TreeModel(session_, this);
    tree_ = new QTreeView(this);
    tree_->setModel(model_);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tree_->header()->setStretchLastSection(true);
    tree_->setColumnWidth(TreeModel::Name, 300);
    tree_->setColumnWidth(TreeModel::Type, 90);
    tree_->setColumnWidth(TreeModel::Offset, 90);

    inspector_ = new Inspector(this);

    auto* center = new QWidget(this);
    auto* center_layout = new QVBoxLayout(center);
    center_layout->setContentsMargins(0, 0, 0, 0);
    center_layout->setSpacing(6);
    center_layout->addWidget(make_header());
    center_layout->addWidget(list_block(tree_, center));

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(with_inspector(center, inspector_, this));

    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this, &TreeView::show_details);
    connect(model_, &QAbstractItemModel::modelReset, this, &TreeView::show_details);
    show_details();
}

QWidget* TreeView::make_header() {
    auto* bar = new QWidget(this);
    bank_ = new QComboBox(bar);
    bank_->setMinimumWidth(220);
    search_ = new QLineEdit(bar);
    search_->setPlaceholderText(tr("Найти узел, значение или имя — Enter: следующее"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);
    found_ = new QLabel(bar);
    found_->setObjectName(QStringLiteral("muted"));

    auto* layout = new QHBoxLayout(bar);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(bank_);
    layout->addWidget(search_, 1);
    layout->addWidget(found_);

    connect(bank_, &QComboBox::currentIndexChanged, this, [this](int index) {
        const auto bank = bank_->itemData(index);
        const auto& banks = session_.workspace().banks();
        const auto number = bank.isValid() ? bank.toULongLong() : banks.size();
        model_->set_bank(number < banks.size() ? banks[number].root.get() : nullptr);
    });
    connect(search_, &QLineEdit::returnPressed, this, &TreeView::find_next);
    connect(search_, &QLineEdit::textChanged, found_, &QLabel::clear);
    return bar;
}

void TreeView::fill_banks() {
    const auto* current = model_->bank();
    QSignalBlocker block(bank_);
    bank_->clear();
    const auto& banks = session_.workspace().banks();
    int selected = banks.empty() ? -1 : 0;
    for (std::size_t i = 0; i < banks.size(); ++i) {
        bank_->addItem(bank_label(banks[i]), QVariant::fromValue(static_cast<qulonglong>(i)));
        if (banks[i].root.get() == current) {
            selected = static_cast<int>(i);
        }
    }
    bank_->setCurrentIndex(selected);
    model_->set_bank(selected >= 0 ? banks[static_cast<std::size_t>(selected)].root.get() : nullptr);
}

void TreeView::rebuild() {
    fill_banks();
}

void TreeView::refresh() {
    model_->refresh();
    show_details();
}

void TreeView::show_bank(const wwiser::Root* bank) {
    const auto index = session_.workspace().bank_index(*bank);
    if (index && bank_->currentIndex() != static_cast<int>(*index)) {
        bank_->setCurrentIndex(static_cast<int>(*index));
    }
}

void TreeView::select(const wwiser::Node* node) {
    if (!node) {
        return;
    }
    show_bank(&node->root());
    const QModelIndex index = model_->index_of(node);
    tree_->setCurrentIndex(index);
    tree_->scrollTo(index, QAbstractItemView::PositionAtCenter);
}

bool TreeView::select_object(std::int64_t id) {
    const auto* object = session_.workspace().hierarchy().object(id);
    if (!object) {
        return false;
    }
    select(object);
    return true;
}

void TreeView::find_next() {
    const QString text = search_->text().trimmed();
    if (text.isEmpty() || !model_->bank()) {
        return;
    }
    std::vector<const wwiser::Node*> nodes;
    collect(*model_->bank(), nodes);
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
    found_->setText(tr("не найдено"));
}

void TreeView::show_details() {
    inspector_->clear();
    const auto* node = model_->node(tree_->currentIndex());
    if (!node) {
        inspector_->set_title(model_->bank() ? qs(model_->bank()->filename()) : tr("Нет банка"));
        if (const auto* bank = model_->bank()) {
            inspector_->add_section(tr("Банк"));
            inspector_->add_row(tr("Версия"), QString::number(bank->version()));
            inspector_->add_row(tr("ID"), id_text(bank->id().value_or(0)), true);
            inspector_->add_row(tr("Ошибок разбора"), QString::number(bank->error_count()));
            inspector_->add_row(tr("Не разобрано"), QString::number(bank->skip_count()));
        }
        inspector_->add_text(tr("Выберите поле, чтобы изменить его значение. Размеры чанков и объектов "
                                "пересчитываются при сохранении."));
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

void TreeView::show_node(const wwiser::Node& node) {
    inspector_->set_title(qs(node.name().empty() ? node.tag() : node.name()), qs(node.tag()));
    inspector_->add_section(tr("Узел"));
    inspector_->add_row(tr("Дочерних"), QString::number(node.children().size()));
    if (node.kind() != wwiser::NodeKind::Object) {
        return;
    }
    const auto& object = static_cast<const wwiser::Object&>(node);
    if (const auto* id = wwtools::id_field(object)) {
        inspector_->add_row(tr("ID"), qs(wwiser::python_str(id->value())), true);
        const auto name = wwtools::id_name(*id);
        if (!name.empty()) {
            inspector_->add_row(tr("Имя"), qs(name));
        }
    }
    if (const auto* parent = session_.workspace().hierarchy().parent(object)) {
        auto* go = new QPushButton(icons::get(QStringLiteral("tree")), tr("Перейти к родителю"));
        connect(go, &QPushButton::clicked, this, [this, parent] { select(parent); });
        inspector_->add_widget(go);
    }
}

void TreeView::add_hex(const wwiser::Field& field) {
    if (!field.physical()) {
        return;
    }
    const auto& bank = field.root();
    const auto bytes = bank.reader().data();
    const std::size_t offset = std::min(*field.offset(), bytes.size());
    const std::size_t size = std::min(field.size(), bytes.size() - offset);
    inspector_->add_section(tr("Байты"));
    inspector_->add_row(tr("В файле"), hex(bytes.subspan(offset, size)), true);
    if (session_.workspace().field_change(field) && field.type() != wwiser::FieldType::Gap) {
        try {
            const auto encoded = wwiser::encode_field(bank, field.type(), field.value());
            inspector_->add_row(tr("Запишется"), hex(encoded), true)->setObjectName(QStringLiteral("warning"));
        } catch (const std::exception& e) {
            inspector_->add_text(qs(e.what()), QStringLiteral("warning"));
        }
    }
}

void TreeView::show_field(wwiser::Field& field) {
    const auto& workspace = session_.workspace();
    const auto* change = workspace.field_change(field);
    inspector_->set_title(qs(field.name()), qs(field.type_name()));

    inspector_->add_section(tr("Поле"));
    if (field.physical()) {
        inspector_->add_row(tr("Смещение"), QStringLiteral("0x%1 (%2)")
                                                .arg(QString::number(*field.offset(), 16).toUpper())
                                                .arg(*field.offset()),
                            true);
        inspector_->add_row(tr("Размер"), tr("%1 байт").arg(field.size()));
    }
    inspector_->add_row(tr("Значение"), qs(wwtools::field_text(field)), true);
    if (change) {
        inspector_->add_row(tr("Было"), qs(wwiser::python_str(change->original_value)), true)
            ->setObjectName(QStringLiteral("muted"));
    }
    const auto name = wwtools::id_name(field);
    if (!name.empty()) {
        inspector_->add_row(tr("Имя"), qs(name));
    }
    if (field.is_size()) {
        inspector_->add_text(tr("Размер: пересчитывается при сохранении"));
    }

    if (editable(field) && !field.is_size()) {
        inspector_->add_section(tr("Изменить"));
        auto* editor = new QWidget;
        auto* input = new QLineEdit(edit_text(field.value()), editor);
        input->setFont(monoFont());
        auto* apply_button = new QPushButton(tr("Применить"), editor);
        apply_button->setDefault(true);
        auto* reset_button = new QPushButton(icons::get(QStringLiteral("undo")), tr("Сбросить"), editor);
        reset_button->setEnabled(change != nullptr);
        auto* row = new QHBoxLayout(editor);
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(input, 1);
        row->addWidget(apply_button);
        row->addWidget(reset_button);
        inspector_->add_widget(editor, true);

        wwiser::Field* target = &field;
        const auto apply_input = [this, target, input] { apply(*target, input->text()); };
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
            auto* go = new QPushButton(icons::get(QStringLiteral("tree")),
                                       tr("Перейти к объекту %1").arg(qs(wwtools::object_kind(*object))));
            connect(go, &QPushButton::clicked, this, [this, object] { select(object); });
            inspector_->add_widget(go);
        }
    }
    add_hex(field);
}

void TreeView::apply(wwiser::Field& field, const QString& text) {
    const auto value = parse_value(field.value(), text);
    if (!value) {
        session_.log(wwiser::LogLevel::Warning, tr("%1: «%2» не подходит для типа %3")
                                                    .arg(qs(field.name()), text, qs(field.type_name())));
        return;
    }
    if (const auto error = session_.set_field(field, *value)) {
        session_.log(wwiser::LogLevel::Warning, tr("%1: %2").arg(qs(field.name()), *error));
    }
}

}  // namespace wwgui
