#pragma once

#include <QWidget>

class QAction;
class QBoxLayout;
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
    void name_bases_requested();
    void bases_changed();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void update_columns_layout();

    QWidget* columns_host_ = nullptr;
    QBoxLayout* columns_layout_ = nullptr;
    QWidget* recent_panel_ = nullptr;
    QLabel* empty_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QToolButton* clear_ = nullptr;
    QWidget* bases_panel_ = nullptr;
    QLabel* bases_empty_ = nullptr;
    QScrollArea* bases_scroll_ = nullptr;
    QVBoxLayout* bases_rows_ = nullptr;
    QToolButton* manage_bases_ = nullptr;
    int recent_row_height_ = 48;
    int base_row_height_ = 40;
};

void remember_recent_path(const QString& path);
void forget_recent_path(const QString& path);
}  // namespace wq::gui
