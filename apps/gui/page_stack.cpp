#include "page_stack.h"

#include "focus.h"
#include "page_tabs.h"

#include <QScopedValueRollback>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <utility>

namespace wq::gui {

PageStack::PageStack(QWidget* parent) : QWidget(parent) {
    tabs_ = new PageTabs(this);
    tabs_->hide();
    stack_ = new QStackedWidget(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(tabs_);
    layout->addWidget(stack_, 1);

    connect(tabs_, &PageTabs::chosen, this, [this](int index) {
        emit chosen(index);
        show_page(index);
    });
}

void PageStack::add(const QString& title, QWidget* page) {
    add_page(title, {page, {}, false}, false);
}

void PageStack::add(const QString& title, std::function<QWidget*()> make, const QString& key) {
    add_page(title, {new QWidget(stack_), std::move(make), false, key}, false);
}

void PageStack::add_kept(const QString& title, QWidget* page) {
    add_page(title, {page, {}, true}, true);
}

void PageStack::add_page(const QString& title, Page page, bool aside) {
    stack_->addWidget(page.widget);
    tabs_->add(title, aside);
    pages_.push_back(std::move(page));
    tabs_->setVisible(count() > 1);
}

void PageStack::clear() {
    if (switching_) {
        return;
    }
    const QScopedValueRollback guard(switching_, true);
    leave_shown_page();
    tabs_->clear();
    tabs_->hide();
    const auto pages = std::exchange(pages_, {});
    const auto remove = [this](const Page& page) {
        stack_->removeWidget(page.widget);
        page.widget->hide();
        if (!page.kept) {
            page.widget->deleteLater();
        }
    };
    // The shown page goes last: taking it out would show the next one.
    const QWidget* shown = stack_->currentWidget();
    for (const Page& page : pages) {
        if (page.widget != shown) {
            remove(page);
        }
    }
    for (const Page& page : pages) {
        if (page.widget == shown) {
            remove(page);
        }
    }
}

// The page takes the place of its stand-in.
void PageStack::make(std::size_t index) {
    if (index >= pages_.size() || !pages_[index].make) {
        return;
    }
    QWidget* stand_in = pages_[index].widget;
    auto factory = std::exchange(pages_[index].make, {});
    QWidget* created = factory();
    if (index >= pages_.size() || pages_[index].widget != stand_in) {
        if (created) {
            created->deleteLater();
        }
        return;
    }
    pages_[index].widget = created;
    stack_->insertWidget(stack_->indexOf(stand_in), created);
    stack_->removeWidget(stand_in);
    stand_in->deleteLater();
}

void PageStack::show_page(int index) {
    if (switching_ || index < 0 || index >= count()) {
        return;
    }
    const QScopedValueRollback guard(switching_, true);
    if (index != current()) {
        leave_shown_page();
    }
    if (index >= count()) {
        return;
    }
    const auto at = static_cast<std::size_t>(index);
    make(at);
    if (at >= pages_.size()) {
        return;
    }
    tabs_->set_current(index);
    stack_->setCurrentWidget(pages_[at].widget);
}

// What leaving the page sets off (an editor in it writes its value, a popup
// gives the focus back) happens here, before the stack changes.
void PageStack::leave_shown_page() {
    hold_focus(*this);
    if (QWidget* shown = stack_->currentWidget()) {
        shown->hide();
    }
}

int PageStack::current() const {
    const QWidget* shown = stack_->currentWidget();
    for (std::size_t i = 0; i < pages_.size(); ++i) {
        if (pages_[i].widget == shown) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

QString PageStack::title(int index) const {
    return tabs_->text(index);
}

QString PageStack::key(int index) const {
    if (index < 0 || index >= count()) {
        return {};
    }
    const auto& key = pages_[static_cast<std::size_t>(index)].key;
    return key.isEmpty() ? title(index) : key;
}

QWidget* PageStack::page(int index) const {
    if (index < 0 || index >= count()) {
        return nullptr;
    }
    const Page& page = pages_[static_cast<std::size_t>(index)];
    return page.make ? nullptr : page.widget;
}

QWidget* PageStack::current_page() const {
    return page(current());
}

}  // namespace wq::gui
