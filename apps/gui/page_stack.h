#pragma once

#include <QWidget>

#include <functional>
#include <vector>

class QStackedWidget;

// The pages of the Property Editor under their tabs (page_tabs.h): the only
// place that adds, shows and removes them.
//
// Hiding a page that holds the focus would pass it to the next widget of
// the window, and a list given the focus chooses its first row: the window
// would show another thing while the page is being switched. So the focus
// is taken out of the pages first, into this widget, and the page left is
// hidden before the stack changes. What that sets off (an editor writing
// its value as it closes) must not change the pages meanwhile: the owner
// waits while switching() and calls neither clear() nor show_page().

namespace wq::gui {

class PageTabs;

class PageStack final : public QWidget {
    Q_OBJECT

public:
    explicit PageStack(QWidget* parent = nullptr);

    void add(const QString& title, QWidget* page);
    // Made when its tab is first shown.
    void add(const QString& title, std::function<QWidget*()> make, const QString& key = {});
    // A view kept between selections (the bank fields): its tab at the right
    // end, the page not deleted by clear().
    void add_kept(const QString& title, QWidget* page);
    // Pages are deleted, kept ones are only taken out.
    void clear();

    // Makes the page if it isn't made yet and shows it; no signal.
    void show_page(int index);
    int current() const;
    int count() const noexcept { return static_cast<int>(pages_.size()); }
    QString title(int index) const;
    QString key(int index) const;
    // nullptr for a page not made yet.
    QWidget* page(int index) const;
    QWidget* current_page() const;
    // Pages are being shown or taken out.
    bool switching() const noexcept { return switching_; }

signals:
    // A click chose the tab; its page is shown right after.
    void chosen(int index);

private:
    struct Page {
        QWidget* widget = nullptr;  // a stand-in until made
        std::function<QWidget*()> make;
        bool kept = false;
        QString key;
    };

    void add_page(const QString& title, Page page, bool aside);
    void make(std::size_t index);
    void leave_shown_page();

    PageTabs* tabs_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    std::vector<Page> pages_;
    bool switching_ = false;
};

}  // namespace wq::gui
