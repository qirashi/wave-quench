#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QTreeWidget;

namespace wq::gui {

class Session;

class ProblemsView final : public QWidget {
public:
    explicit ProblemsView(Session& session, QWidget* parent = nullptr);

private:
    void refresh();

    Session& session_;
    QLabel* empty_ = nullptr;
    QPushButton* retry_ = nullptr;
    QTreeWidget* list_ = nullptr;
};

}  // namespace wq::gui
