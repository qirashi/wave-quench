#include "layout_memory.h"

#include "application.h"

#include <QAbstractItemModel>
#include <QAction>
#include <QEvent>
#include <QHeaderView>
#include <QMenu>
#include <QScopedValueRollback>
#include <QSettings>
#include <QSplitter>
#include <QVariantList>
#include <QWidget>

#include <algorithm>
#include <memory>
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

int stretched_column(const QHeaderView& header) {
    if (header.stretchLastSection()) {
        for (int visual = header.count() - 1; visual >= 0; --visual) {
            const int column = header.logicalIndex(visual);
            if (!header.isSectionHidden(column)) {
                return column;
            }
        }
    }
    return -1;
}

bool user_sized(const QHeaderView& header, int column, int stretched) {
    return header.sectionResizeMode(column) == QHeaderView::Interactive && !header.isSectionHidden(column) &&
           column != stretched;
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

void remember_columns(QHeaderView* header, const QString& name, bool visibility_menu) {
    const QString key = QStringLiteral("ui/columns/") + name;
    const QVariantList widths = settings().value(key).toList();
    const int count = std::min(static_cast<int>(widths.size()), header->count());
    const int stretched = stretched_column(*header);
    for (int column = 0; column < count; ++column) {
        const int width = widths[column].toInt();
        if (width > 0 && user_sized(*header, column, stretched)) {
            header->resizeSection(column, width);
        }
    }
    const QString hidden_key = QStringLiteral("ui/hidden-columns/") + name;
    if (visibility_menu) {
        for (const auto& value : settings().value(hidden_key).toList()) {
            const int column = value.toInt();
            if (column > 0 && column < header->count()) {
                header->hideSection(column);
            }
        }
    }
    auto changing_visibility = std::make_shared<bool>(false);
    QObject::connect(header, &QHeaderView::sectionResized, header, [header, key, changing_visibility](int column) {
        const int stretched = stretched_column(*header);
        if (*changing_visibility || !user_sized(*header, column, stretched)) {
            return;
        }
        auto widths = settings().value(key).toList();
        widths.resize(header->count());
        for (int i = 0; i < header->count(); ++i) {
            if (user_sized(*header, i, stretched)) {
                widths[i] = header->sectionSize(i);
            }
        }
        settings().setValue(key, widths);
    });
    if (!visibility_menu) {
        return;
    }
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    const auto show_menu = [header, hidden_key, changing_visibility](const QPoint& pos) {
        QMenu menu(header);
        for (int column = 0; column < header->count(); ++column) {
            auto* action = menu.addAction(header->model()->headerData(column, Qt::Horizontal).toString());
            action->setCheckable(true);
            action->setChecked(!header->isSectionHidden(column));
            action->setEnabled(column != 0);
            const auto toggle = [header, hidden_key, changing_visibility, column](bool visible) {
                const QScopedValueRollback changing(*changing_visibility, true);
                header->setSectionHidden(column, !visible);
                QVariantList hidden;
                for (int i = 1; i < header->count(); ++i) {
                    if (header->isSectionHidden(i)) {
                        hidden << i;
                    }
                }
                settings().setValue(hidden_key, hidden);
            };
            QObject::connect(action, &QAction::toggled, header, toggle);
        }
        menu.exec(header->viewport()->mapToGlobal(pos));
    };
    QObject::connect(header, &QWidget::customContextMenuRequested, header, show_menu);
}

}  // namespace wq::gui
