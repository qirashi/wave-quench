#pragma once

#include <QTreeWidget>

#include <cstdint>

// The children of a Switch container under the values that play them. A
// child dragged onto another value moves to it; with Ctrl the new value plays
// it as well. The list only tells what was asked: the edit rebuilds the view.

namespace wq::gui {

class SwitchAssignList final : public QTreeWidget {
    Q_OBJECT

public:
    explicit SwitchAssignList(QWidget* parent = nullptr);

    // A value of the switch; 0: the children no value plays.
    QTreeWidgetItem* add_value(std::int64_t value, const QString& title);
    void add_child(QTreeWidgetItem* value, std::int64_t child, const QIcon& icon, const QString& title,
                   const QString& note);
    // Tall enough for every row: the list sits in a scrolled page.
    void fit_height();

signals:
    // `from` 0: the child is added to `to`, it stays where it was.
    void moved(std::int64_t child, std::int64_t from, std::int64_t to);
    void opened(std::int64_t child);

protected:
    Qt::DropActions supportedDropActions() const override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    QTreeWidgetItem* value_at(const QPoint& position) const;
    static bool has_child(const QTreeWidgetItem* value, std::int64_t child);
};

}  // namespace wq::gui
