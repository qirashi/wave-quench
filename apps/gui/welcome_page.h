#pragma once

#include <QWidget>

class QAction;
class QLabel;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace wq::gui {
enum class WelcomeSurface { Dock, Workspace };

QWidget* make_welcome_page(const QList<QAction*>& actions, QWidget* parent);
void paint_welcome(QWidget& widget, const QRect& area, const QList<QAction*>& actions, WelcomeSurface surface);

class RecentPage final : public QWidget {
    Q_OBJECT

public:
    explicit RecentPage(QWidget* parent);
    void refresh();

signals:
    void open_requested(const QString& path);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    QWidget* panel_ = nullptr;
    QLabel* empty_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QToolButton* clear_ = nullptr;
};

void remember_recent_path(const QString& path);
void forget_recent_path(const QString& path);
}  // namespace wq::gui
