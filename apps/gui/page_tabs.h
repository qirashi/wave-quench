#pragma once

#include <QWidget>

#include <vector>

class QButtonGroup;
class QResizeEvent;
class QToolButton;

// The tabs of the Property Editor: pills in a row, one of them current, drawn
// like the tabs of the style (style.cpp). A tab set aside stands at the right
// end, apart from the others. A tab's index is the order it was added in.

namespace wq::gui {

class PageTabs final : public QWidget {
    Q_OBJECT

public:
    explicit PageTabs(QWidget* parent = nullptr);

    void add(const QString& title, bool aside = false);
    void clear();
    int count() const noexcept { return static_cast<int>(buttons_.size()); }
    int current() const;
    // Makes a tab current without telling of it.
    void set_current(int index);
    QString text(int index) const;

signals:
    // A click made the tab current.
    void chosen(int index);

private:
    void resizeEvent(QResizeEvent* event) override;
    void reflow();
    struct Tab {
        QToolButton* button;
        bool aside;
    };
    QButtonGroup* group_ = nullptr;
    std::vector<Tab> buttons_;
};

}  // namespace wq::gui
