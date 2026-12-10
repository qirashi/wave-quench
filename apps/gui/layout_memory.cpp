#include "layout_memory.h"

#include "application.h"

#include <QEvent>
#include <QHeaderView>
#include <QAbstractItemModel>
#include <QMenu>
#include <QAction>
#include <QSettings>
#include <QSplitter>
#include <QVariantList>
#include <QWidget>

#include <algorithm>
#include <utility>

namespace wq::gui {
namespace {

// Keeps the geometry of the window it watches when the window hides:
// closed, cancelled or accepted alike.
class GeometryKeeper final : public QObject {
public:
    GeometryKeeper(QWidget* window, QString key) : QObject(window), window_(window), key_(std::move(key)) {
        window->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == window_ && event->type() == QEvent::Hide) {
            settings().setValue(key_, window_->saveGeometry());
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QWidget* window_;
    QString key_;
};

// The stretched last column takes what is left: its width isn't the user's.
bool user_sized(const QHeaderView& header, int column) {
    const bool stretched_last = header.stretchLastSection() && column == header.count() - 1;
    return header.sectionResizeMode(column) == QHeaderView::Interactive && !stretched_last;
}

QVariantList column_widths(const QHeaderView& header) {
    QVariantList widths;
    for (int column = 0; column < header.count(); ++column) {
        widths << (user_sized(header, column) ? header.sectionSize(column) : 0);
    }
    return widths;
}

}  // namespace

void remember_geometry(QWidget* window, const QString& name) {
    const QString key = QStringLiteral("ui/windows/") + name;
    window->restoreGeometry(settings().value(key).toByteArray());
    new GeometryKeeper(window, key);
}

void remember_splitter(QSplitter* splitter, const QString& name) {
    const QString key = QStringLiteral("ui/splitters/") + name;
    splitter->restoreState(settings().value(key).toByteArray());
    QObject::connect(splitter, &QSplitter::splitterMoved, splitter,
                     [splitter, key] { settings().setValue(key, splitter->saveState()); });
}

void remember_columns(QHeaderView* header, const QString& name) {
    const QString key = QStringLiteral("ui/columns/") + name;
    const QVariantList widths = settings().value(key).toList();
    const int count = std::min(static_cast<int>(widths.size()), header->count());
    for (int column = 0; column < count; ++column) {
        const int width = widths[column].toInt();
        if (width > 0 && user_sized(*header, column)) {
            header->resizeSection(column, width);
        }
    }
    QObject::connect(header, &QHeaderView::sectionResized, header, [header, key](int column) {
        if (user_sized(*header, column) && !header->property("changingColumnVisibility").toBool()) {
            auto widths = column_widths(*header);
            const auto previous = settings().value(key).toList();
            for (int i = 0; i < widths.size() && i < previous.size(); ++i) {
                if (header->isSectionHidden(i)) {
                    widths[i] = previous[i];
                }
            }
            settings().setValue(key, widths);
        }
    });
}

void column_visibility_menu(QHeaderView* header, const QString& name) {
    const QString key = QStringLiteral("ui/hidden-columns/") + name;
    {
        header->setProperty("changingColumnVisibility", true);
        for (const auto& value : settings().value(key).toList()) {
            const int column = value.toInt();
            if (column > 0 && column < header->count()) {
                header->hideSection(column);
            }
        }
        header->setProperty("changingColumnVisibility", false);
    }
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(header, &QWidget::customContextMenuRequested, header, [header, key](const QPoint& pos) {
        QMenu menu(header);
        for (int column = 0; column < header->count(); ++column) {
            auto* action = menu.addAction(header->model()->headerData(column, Qt::Horizontal).toString());
            action->setCheckable(true);
            action->setChecked(!header->isSectionHidden(column));
            action->setEnabled(column != 0);
            QObject::connect(action, &QAction::toggled, header, [header, key, column](bool visible) {
                header->setProperty("changingColumnVisibility", true);
                header->setSectionHidden(column, !visible);
                header->setProperty("changingColumnVisibility", false);
                QVariantList hidden;
                for (int i = 1; i < header->count(); ++i) {
                    if (header->isSectionHidden(i)) {
                        hidden << i;
                    }
                }
                settings().setValue(key, hidden);
            });
        }
        menu.exec(header->viewport()->mapToGlobal(pos));
    });
}

}  // namespace wq::gui
