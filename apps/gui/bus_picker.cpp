#include "bus_picker.h"

#include "gui_text.h"
#include "object_kinds.h"

#include <wwiser/hierarchy.h>

#include <QFrame>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>
#include <QScreen>
#include <QStackedWidget>
#include <QStyleOption>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace wq::gui {
namespace {

constexpr int kBusId = Qt::UserRole;

class BusPopup final : public QFrame {
public:
    explicit BusPopup(QWidget* parent)
#ifdef _WIN32
        : QFrame(parent, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint) {
        setObjectName(QStringLiteral("busPickerPopup"));
        setAttribute(Qt::WA_TranslucentBackground);
    }
#else
        : QFrame(parent, Qt::Popup) {
        setObjectName(QStringLiteral("busPickerPopup"));
    }
#endif

protected:
    void paintEvent(QPaintEvent*) override {
        QStyleOption option;
        option.initFrom(this);
        QPainter painter(this);
        style()->drawPrimitive(QStyle::PE_PanelMenu, &option, &painter, this);
    }
};

}  // namespace

BusPicker::BusPicker(QWidget* parent) : QComboBox(parent) {
    setSizeAdjustPolicy(AdjustToMinimumContentsLengthWithIcon);
    setAccessibleName(tx(Text::CommonBus));
}

void BusPicker::set_buses(const wwiser::Hierarchy& hierarchy, wq::Editor editor, const wwiser::Object* owner,
                          std::optional<std::int64_t> current, const QString& current_title) {
    const auto selected = current ? current : bus();
    hidePopup();
    buses_.clear();
    const auto owner_id = owner ? wwiser::Hierarchy::id(*owner) : std::nullopt;
    std::unordered_set<std::int64_t> seen;
    for (const auto* object : hierarchy.objects()) {
        if (!wwiser::Hierarchy::is_bus(*object)) {
            continue;
        }
        const auto id = wwiser::Hierarchy::id(*object);
        if (!id || *id == 0 || !seen.insert(*id).second) {
            continue;
        }
        const auto* parent = hierarchy.parent(*object);
        const auto parent_id = parent ? wwiser::Hierarchy::id(*parent).value_or(0) : 0;
        const bool selectable = id != owner_id && (editor != wq::Editor::AuxBus || object->name() == "CAkAuxBus");
        buses_.push_back({*id, parent_id, object_title(*object), object_icon(*object), selectable, {}});
    }
    std::ranges::sort(buses_, [](const Bus& a, const Bus& b) {
        const bool a_named = !a.title.startsWith(QLatin1Char('#'));
        const bool b_named = !b.title.startsWith(QLatin1Char('#'));
        return a_named != b_named ? a_named : QString::compare(a.title, b.title, Qt::CaseInsensitive) < 0;
    });

    if (current) {
        // A field can be cleared or still refer to a bus from a closed bank.
        buses_.insert(buses_.begin(), {0, 0, tx(Text::BusPickerNone) + QStringLiteral(" (0)"), {}, true, {}});
        if (*current != 0 && !seen.contains(*current)) {
            buses_.push_back({*current, 0, current_title, {}, true, {}});
        }
    }
    const auto active = selected ? std::ranges::find(buses_, *selected, &Bus::id) : buses_.end();
    if (active != buses_.end()) {
        display(*active);
    } else if (const auto first = std::ranges::find(buses_, true, &Bus::selectable); first != buses_.end()) {
        display(*first);
    } else {
        clear();
        setToolTip({});
    }
    setEnabled(current.has_value() || !buses_.empty());
    if (tree_) {
        fill_tree();
    }
}

std::optional<std::int64_t> BusPicker::bus() const {
    const auto id = currentData();
    return id.isValid() ? std::optional<std::int64_t>(id.toLongLong()) : std::nullopt;
}

void BusPicker::display(const Bus& bus) {
    const auto id = QVariant::fromValue<qlonglong>(bus.id);
    if (count() == 0) {
        addItem(bus.icon, bus.title, id);
    } else {
        setItemText(0, bus.title);
        setItemIcon(0, bus.icon);
        setItemData(0, id);
    }
    setToolTip(bus.title);
}

void BusPicker::create_popup() {
    popup_ = new BusPopup(this);
    popup_->installEventFilter(this);
    search_ = new QLineEdit(popup_);
    localized(search_, Text::BusPickerSearch, &QLineEdit::setPlaceholderText);
    search_->setAccessibleName(search_->placeholderText());
    search_->setClearButtonEnabled(true);
    search_->installEventFilter(this);
    lists_ = new QStackedWidget(popup_);
    tree_ = new QTreeWidget(lists_);
    matches_ = new QTreeWidget(lists_);
    matches_->setRootIsDecorated(false);
    for (auto* list : {tree_, matches_}) {
        list->setHeaderHidden(true);
        list->setUniformRowHeights(true);
        list->setExpandsOnDoubleClick(false);
        list->setTextElideMode(Qt::ElideMiddle);
        list->installEventFilter(this);
        lists_->addWidget(list);
        connect(list, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) { pick(item); });
    }
    auto* layout = new QVBoxLayout(popup_);
    layout->setContentsMargins(5, 5, 5, 5);
    layout->setSpacing(4);
    layout->addWidget(search_);
    layout->addWidget(lists_);
    connect(search_, &QLineEdit::textChanged, this, &BusPicker::filter);
    fill_tree();
}

QTreeWidgetItem* BusPicker::make_item(const Bus& bus, const QString& title) const {
    auto* item = new QTreeWidgetItem({title});
    item->setIcon(0, bus.icon);
    item->setToolTip(0, QStringLiteral("%1 (%2)").arg(bus.path).arg(bus.id));
    if (bus.selectable) {
        item->setData(0, kBusId, QVariant::fromValue<qlonglong>(bus.id));
    } else {
        item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
        item->setForeground(0, tree_->palette().brush(QPalette::Disabled, QPalette::Text));
    }
    return item;
}

void BusPicker::fill_tree() {
    tree_->clear();
    std::unordered_map<std::int64_t, std::size_t> indices;
    for (std::size_t i = 0; i < buses_.size(); ++i) {
        indices.emplace(buses_[i].id, i);
    }
    std::vector<std::vector<std::size_t>> children(buses_.size());
    std::vector<std::size_t> roots;
    for (std::size_t i = 0; i < buses_.size(); ++i) {
        const auto parent = indices.find(buses_[i].parent);
        if (buses_[i].parent == 0 || parent == indices.end()) {
            roots.push_back(i);
        } else {
            children[parent->second].push_back(i);
        }
    }

    std::vector<bool> added(buses_.size());
    const auto add_branch = [&](auto& self, std::size_t i, QTreeWidgetItem* parent, const QString& path) -> void {
        if (added[i]) {
            return;
        }
        added[i] = true;
        auto& bus = buses_[i];
        bus.path = path.isEmpty() ? bus.title : path + QStringLiteral(" / ") + bus.title;
        std::unique_ptr<QTreeWidgetItem> item(make_item(bus, bus.title));
        for (const auto child : children[i]) {
            self(self, child, item.get(), bus.path);
        }
        if (bus.selectable || item->childCount() != 0) {
            parent->addChild(item.release());
        }
    };
    auto* root = tree_->invisibleRootItem();
    for (const auto i : roots) {
        add_branch(add_branch, i, root, {});
    }
    // Keep buses with cyclic parent links reachable.
    for (std::size_t i = 0; i < buses_.size(); ++i) {
        add_branch(add_branch, i, root, {});
    }
}

void BusPicker::filter() {
    const auto query = search_->text().trimmed();
    matches_->clear();
    if (query.isEmpty()) {
        lists_->setCurrentWidget(tree_);
        return;
    }
    for (const auto& bus : buses_) {
        if (bus.selectable &&
            (bus.path.contains(query, Qt::CaseInsensitive) || QString::number(bus.id).contains(query))) {
            matches_->addTopLevelItem(make_item(bus, bus.path));
        }
    }
    if (auto* first = matches_->topLevelItem(0)) {
        matches_->setCurrentItem(first);
    } else {
        auto* empty = new QTreeWidgetItem({tx(Text::BusPickerNoMatches)});
        empty->setFlags(Qt::NoItemFlags);
        matches_->addTopLevelItem(empty);
    }
    lists_->setCurrentWidget(matches_);
}

void BusPicker::showPopup() {
    if (popup_ && popup_->isVisible()) {
        return;
    }
    emit popup_opening();
    if (buses_.empty()) {
        return;
    }
    if (!popup_) {
        create_popup();
    }
    picked_ = false;
    search_->clear();
    const auto selected = bus();
    for (QTreeWidgetItemIterator it(tree_); selected && *it; ++it) {
        const auto id = (*it)->data(0, kBusId);
        if (id.isValid() && id.toLongLong() == *selected) {
            for (auto* ancestor = (*it)->parent(); ancestor; ancestor = ancestor->parent()) {
                ancestor->setExpanded(true);
            }
            tree_->setCurrentItem(*it);
            break;
        }
    }

    const auto anchor = mapToGlobal(QPoint(0, 0));
    const auto available = screen()->availableGeometry();
    const int popup_width = std::min(std::max(width(), 420), available.width());
    const int below = available.bottom() + 1 - (anchor.y() + height());
    const int above = anchor.y() - available.top();
    const bool open_above = below < 340 && above > below;
    const int popup_height = std::clamp(open_above ? above : below, 1, 340);
    const int x = std::clamp(anchor.x(), available.left(), available.right() + 1 - popup_width);
    const int y = open_above ? anchor.y() - popup_height : anchor.y() + height();
    popup_->setGeometry(x, y, popup_width, popup_height);
    popup_->show();
    search_->setFocus(Qt::PopupFocusReason);
    tree_->scrollToItem(tree_->currentItem(), QAbstractItemView::PositionAtCenter);
}

void BusPicker::hidePopup() {
    if (popup_) {
        popup_->hide();
    }
}

void BusPicker::pick(QTreeWidgetItem* item) {
    if (!item) {
        return;
    }
    const auto id = item->data(0, kBusId);
    if (id.isValid()) {
        const auto bus = std::ranges::find(buses_, id.toLongLong(), &Bus::id);
        if (bus != buses_.end()) {
            if (this->bus() != bus->id) {
                display(*bus);
            }
            picked_ = true;
            hidePopup();
        }
    }
}

bool BusPicker::eventFilter(QObject* object, QEvent* event) {
    if (object == popup_ && event->type() == QEvent::Hide) {
        emit popup_closed(picked_);
    }
    if (event->type() == QEvent::KeyPress) {
        const auto key = static_cast<QKeyEvent*>(event)->key();
        auto* list = static_cast<QTreeWidget*>(lists_->currentWidget());
        if (key == Qt::Key_Escape) {
            hidePopup();
            return true;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter) {
            pick(list->currentItem());
            return true;
        }
        if (object == search_ && (key == Qt::Key_Down || key == Qt::Key_Up)) {
            list->setFocus(Qt::TabFocusReason);
            return true;
        }
    }
    return QComboBox::eventFilter(object, event);
}

void BusPicker::hideEvent(QHideEvent* event) {
    hidePopup();
    QComboBox::hideEvent(event);
}

void BusPicker::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
        case Qt::Key_Space:
        case Qt::Key_Down:
        case Qt::Key_Up:
        case Qt::Key_F4:
        case Qt::Key_Enter:
        case Qt::Key_Return: showPopup(); break;
        default: QComboBox::keyPressEvent(event); break;
    }
}

void BusPicker::wheelEvent(QWheelEvent* event) {
    event->ignore();
}

}  // namespace wq::gui
