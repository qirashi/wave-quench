#pragma once

#include "core/value_spec.h"

#include <QComboBox>

#include <cstdint>
#include <optional>
#include <vector>

class QFrame;
class QLineEdit;
class QStackedWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace wwiser {
class Hierarchy;
class Object;
}  // namespace wwiser

namespace wq::gui {

class BusPicker final : public QComboBox {
    Q_OBJECT

public:
    explicit BusPicker(QWidget* parent = nullptr);

    void set_buses(const wwiser::Hierarchy& hierarchy, wq::Editor editor, const wwiser::Object* owner = nullptr,
                   std::optional<std::int64_t> current = {}, const QString& current_title = {});
    std::optional<std::int64_t> bus() const;

    void showPopup() override;
    void hidePopup() override;

signals:
    void popup_opening();
    void popup_closed(bool picked);

protected:
    bool eventFilter(QObject* object, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct Bus {
        std::int64_t id;
        std::int64_t parent;
        QString title;
        QIcon icon;
        bool selectable;
        QString path;
    };

    void create_popup();
    void fill_tree();
    void filter();
    QTreeWidgetItem* make_item(const Bus& bus, const QString& title) const;
    void display(const Bus& bus);
    void pick(QTreeWidgetItem* item);

    std::vector<Bus> buses_;
    QFrame* popup_ = nullptr;
    QLineEdit* search_ = nullptr;
    QStackedWidget* lists_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QTreeWidget* matches_ = nullptr;
    bool picked_ = false;
};

}  // namespace wq::gui
