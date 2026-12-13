#include "page_tabs.h"

#include "style_parts.h"

#include <QButtonGroup>
#include <QResizeEvent>
#include <QToolButton>

#include <algorithm>

namespace wq::gui {
namespace {

constexpr int kTabSpacing = 2;

}  // namespace

PageTabs::PageTabs(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    setMinimumWidth(0);
    group_ = new QButtonGroup(this);
    group_->setExclusive(true);
    connect(group_, &QButtonGroup::idClicked, this, &PageTabs::chosen);
}

void PageTabs::add(const QString& title, bool aside) {
    auto* button = new QToolButton(this);
    button->setObjectName(QStringLiteral("tab"));
    button->setText(title);
    button->setToolTip(title);
    button->setCheckable(true);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setFocusPolicy(Qt::NoFocus);
    button->setFixedHeight(style_parts::pill_height(button->fontMetrics()));
    group_->addButton(button, count());
    buttons_.push_back({button, aside});
    button->show();
    reflow();
}

void PageTabs::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    reflow();
}

void PageTabs::reflow() {
    int x = 0;
    int y = 0;
    int row_height = 0;
    const int available = width();
    const auto place = [&](QToolButton* button) {
        const int button_width = std::min(available, button->sizeHint().width());
        if (x > 0 && x + button_width > available) {
            y += row_height + kTabSpacing;
            x = 0;
            row_height = 0;
        }
        button->setGeometry(x, y, button_width, button->height());
        x += button_width + kTabSpacing;
        row_height = std::max(row_height, button->height());
    };
    int aside_width = -kTabSpacing;
    for (const auto& tab : buttons_) {
        if (tab.aside) {
            aside_width += tab.button->sizeHint().width() + kTabSpacing;
        } else {
            place(tab.button);
        }
    }
    if (aside_width > 0 && x + aside_width <= available) {
        x = available - aside_width;
    }
    for (const auto& tab : buttons_) {
        if (tab.aside) {
            place(tab.button);
        }
    }
    const int total = y + row_height;
    if (minimumHeight() != total) {
        setFixedHeight(total);
    }
}

void PageTabs::clear() {
    for (const auto& [button, aside] : buttons_) {
        group_->removeButton(button);
        button->hide();  // deleted later, but gone from the row now
        button->deleteLater();
    }
    buttons_.clear();
    reflow();
}

int PageTabs::current() const {
    return group_->checkedId();
}

void PageTabs::set_current(int index) {
    if (index >= 0 && index < count()) {
        buttons_[static_cast<std::size_t>(index)].button->setChecked(true);
    }
}

QString PageTabs::text(int index) const {
    return index >= 0 && index < count() ? buttons_[static_cast<std::size_t>(index)].button->text() : QString();
}

}  // namespace wq::gui
