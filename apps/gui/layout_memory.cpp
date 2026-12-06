#include "layout_memory.h"

#include "application.h"

#include <QEvent>
#include <QHeaderView>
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

QString splitter_key(const QString& name) {
    return QStringLiteral("ui/splitters/") + name;
}

}  // namespace

void remember_geometry(QWidget* window, const QString& name) {
    const QString key = QStringLiteral("ui/windows/") + name;
    window->restoreGeometry(settings().value(key).toByteArray());
    new GeometryKeeper(window, key);
}

void remember_splitter(QSplitter* splitter, const QString& name) {
    splitter->restoreState(settings().value(splitter_key(name)).toByteArray());
    QObject::connect(splitter, &QSplitter::splitterMoved, splitter,
                     [splitter, name] { keep_splitter(*splitter, name); });
}

void keep_splitter(const QSplitter& splitter, const QString& name) {
    settings().setValue(splitter_key(name), splitter.saveState());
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
        if (user_sized(*header, column)) {
            settings().setValue(key, column_widths(*header));
        }
    });
}

}  // namespace wq::gui
