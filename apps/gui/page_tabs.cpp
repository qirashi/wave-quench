#include "page_tabs.h"

#include "style_parts.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QToolButton>

namespace wq::gui {

PageTabs::PageTabs(QWidget* parent) : QWidget(parent) {
    layout_ = new QHBoxLayout(this);
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(2);
    layout_->addStretch(1);
    group_ = new QButtonGroup(this);
    group_->setExclusive(true);
    connect(group_, &QButtonGroup::idClicked, this, &PageTabs::chosen);
}

void PageTabs::add(const QString& title, bool aside) {
    auto* button = new QToolButton(this);
    button->setObjectName(QStringLiteral("tab"));
    button->setText(title);
    button->setCheckable(true);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    button->setFocusPolicy(Qt::NoFocus);
    button->setFixedHeight(style_parts::pill_height(button->fontMetrics()));
    group_->addButton(button, count());
    buttons_.push_back(button);
    if (aside) {
        layout_->addWidget(button);
    } else {
        layout_->insertWidget(main_count_++, button);
    }
}

void PageTabs::clear() {
    for (QToolButton* button : buttons_) {
        group_->removeButton(button);
        layout_->removeWidget(button);
        button->hide();  // deleted later, but gone from the row now
        button->deleteLater();
    }
    buttons_.clear();
    main_count_ = 0;
}

int PageTabs::current() const {
    return group_->checkedId();
}

void PageTabs::set_current(int index) {
    if (index >= 0 && index < count()) {
        buttons_[static_cast<std::size_t>(index)]->setChecked(true);
    }
}

QString PageTabs::text(int index) const {
    return index >= 0 && index < count() ? buttons_[static_cast<std::size_t>(index)]->text() : QString();
}

}  // namespace wq::gui
