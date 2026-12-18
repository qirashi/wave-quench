#include "welcome_page.h"

#include "application.h"
#include "gui_text.h"
#include "qt_text.h"

#include "core/mod_project.h"
#include "icons/icons.h"

#include <QAbstractButton>
#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace wq::gui {
namespace {
const auto kRecentKey = QStringLiteral("ui/recentProjects");
constexpr int kRecentLimit = 8;

QStringList recent_paths() {
    return settings().value(kRecentKey).toStringList();
}

void remove_recent(QStringList& paths, const QString& path) {
    paths.removeIf([&path](const QString& entry) { return entry.compare(path, Qt::CaseInsensitive) == 0; });
}

QPixmap watermark(const QColor& ground, bool dark, WelcomeSurface surface) {
    const int offset = dark ? 9 : 16;
    const QColor shade(qMax(0, ground.red() - offset), qMax(0, ground.green() - offset),
                       qMax(0, ground.blue() - offset));
    static const QPixmap source(QStringLiteral(":/app/icon/WaveQuench-watermark.png"));
    struct TintedLogo {
        QColor shade;
        QPixmap pixmap;
    };
    static TintedLogo dock_logo;
    static TintedLogo workspace_logo;
    auto& logo = surface == WelcomeSurface::Workspace ? workspace_logo : dock_logo;
    if (!source.isNull() && shade != logo.shade) {
        logo.pixmap = source.copy();
        QPainter mask(&logo.pixmap);
        mask.setCompositionMode(QPainter::CompositionMode_SourceIn);
        mask.fillRect(logo.pixmap.rect(), shade);
        logo.shade = shade;
    }
    return logo.pixmap;
}

struct ShortcutRow {
    QString label;
    QStringList keys;

    int key_width(const QFontMetrics& metrics, int separator_width) const {
        int width = qMax(0, static_cast<int>(keys.size()) - 1) * separator_width;
        for (const auto& key : keys) {
            width += metrics.horizontalAdvance(key) + 13;
        }
        return width;
    }
};

ShortcutRow shortcut_row(const QAction& action) {
    QString label = action.text();
    label.remove(QLatin1Char('&'));
    if (label.endsWith(QChar(0x2026))) {
        label.chop(1);
    }
    const QString shortcut = action.shortcut().toString(QKeySequence::NativeText).toUpper();
    return {std::move(label), shortcut.split(QLatin1Char('+'), Qt::SkipEmptyParts)};
}

class Welcome final : public QWidget {
public:
    Welcome(QList<QAction*> actions, QWidget* parent) : QWidget(parent), actions_(std::move(actions)) {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
        for (auto* action : actions_) {
            connect(action, &QAction::changed, this, QOverload<>::of(&QWidget::update));
        }
        bind_ui_text(this, [this] { update(); });
    }

protected:
    void paintEvent(QPaintEvent*) override { paint_welcome(*this, rect(), actions_, WelcomeSurface::Dock); }

private:
    QList<QAction*> actions_;
};

class RecentRow final : public QAbstractButton {
public:
    RecentRow(const QString& path, QWidget* parent) : QAbstractButton(parent), path_(path) {
        const QFileInfo info(path);
        const bool folder = info.isDir() || !path.endsWith(qs(wq::kModProjectExtension), Qt::CaseInsensitive);
        name_ = folder ? info.fileName() : info.completeBaseName();
        if (name_.isEmpty())
            name_ = QDir::toNativeSeparators(path);
        icon_ = icons::get(folder ? QStringLiteral("folder") : QStringLiteral("object"));
        setAccessibleName(name_);
        setToolTip(QDir::toNativeSeparators(path));
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setAttribute(Qt::WA_Hover);
    }

    QSize sizeHint() const override { return {0, qMax(48, fontMetrics().height() * 2 + 16)}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto window = palette().color(QPalette::Window);
        const bool dark = window.lightness() < 128;
        const QColor base = dark ? window.darker(125) : window.darker(104);
        const QColor fill = isDown() ? (dark ? base.lighter(120) : base.darker(108))
                               : underMouse() ? (dark ? base.lighter(110) : base.darker(103))
                                              : base;
        p.setBrush(fill);
        p.setPen(hasFocus() ? palette().color(QPalette::Highlight) : (dark ? window.lighter(145) : window.darker(118)));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
        const int center = height() / 2;
        icon_.paint(&p, QRect(12, center - 11, 22, 22));
        const int left = 44;
        const int available = qMax(0, width() - left - 30);
        const QFontMetrics fm(font());
        p.setPen(palette().color(QPalette::WindowText));
        p.drawText(QRect(left, center - fm.height() - 1, available, fm.height()), Qt::AlignVCenter | Qt::AlignLeft,
                   fm.elidedText(name_, Qt::ElideRight, available));
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(QRect(left, center + 1, available, fm.height()), Qt::AlignVCenter | Qt::AlignLeft,
                   fm.elidedText(QDir::toNativeSeparators(path_), Qt::ElideMiddle, available));
        p.setPen(QPen(palette().color(QPalette::PlaceholderText), 1.5, Qt::SolidLine, Qt::RoundCap));
        const int x = width() - 15;
        p.drawLine(QPointF(x - 3, center - 4), QPointF(x + 1, center));
        p.drawLine(QPointF(x + 1, center), QPointF(x - 3, center + 4));
    }

private:
    QString path_;
    QString name_;
    QIcon icon_;
};

}  // namespace

RecentPage::RecentPage(QWidget* parent) : QWidget(parent) {
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    layout->addStretch(1);
    auto* icon = new QLabel(this);
    icon->setAlignment(Qt::AlignCenter);
    icon->setPixmap(icons::get(QStringLiteral("open-folder")).pixmap(32, 32));
    layout->addWidget(icon);
    auto* hint = localized(new QLabel(this), Text::WelcomeDropFiles);
    hint->setObjectName(QStringLiteral("muted"));
    hint->setAlignment(Qt::AlignCenter);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto* formats = new QLabel(QStringLiteral("BNK / PCK / WEM / WQMOD"), this);
    formats->setObjectName(QStringLiteral("muted"));
    formats->setAlignment(Qt::AlignCenter);
    layout->addWidget(formats);
    layout->addSpacing(14);
    panel_ = new QWidget(this);
    panel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* column = new QVBoxLayout(panel_);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(6);
    auto* heading = new QHBoxLayout;
    heading->setContentsMargins(2, 0, 2, 0);
    auto* title = localized(new QLabel(panel_), Text::WelcomeRecent);
    title->setObjectName(QStringLiteral("muted"));
    title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    heading->addWidget(title, 1);
    clear_ = new QToolButton(panel_);
    clear_->setIcon(icons::get(QStringLiteral("delete")));
    clear_->setIconSize(QSize(16, 16));
    clear_->setAutoRaise(true);
    clear_->setCursor(Qt::PointingHandCursor);
    localized(clear_, Text::WelcomeClearRecent, &QWidget::setToolTip);
    localized(clear_, Text::WelcomeClearRecent, &QWidget::setAccessibleName);
    heading->addWidget(clear_);
    column->addLayout(heading);
    empty_ = localized(new QLabel(panel_), Text::WelcomeNoRecent);
    empty_->setObjectName(QStringLiteral("muted"));
    empty_->setWordWrap(true);
    column->addWidget(empty_);
    scroll_ = new QScrollArea(panel_);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    scroll_->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    auto* rows = new QWidget;
    rows->setAutoFillBackground(false);
    rows_ = new QVBoxLayout(rows);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(6);
    rows_->setAlignment(Qt::AlignTop);
    scroll_->setWidget(rows);
    column->addWidget(scroll_);
    layout->addWidget(panel_, 0, Qt::AlignHCenter);
    layout->addStretch(1);
    connect(clear_, &QToolButton::clicked, this, [this] {
        settings().remove(kRecentKey);
        refresh();
    });
    refresh();
}

void RecentPage::refresh() {
    while (auto* item = rows_->takeAt(0)) {
        auto* widget = item->widget();
        widget->hide();
        widget->deleteLater();
        delete item;
    }
    const auto paths = recent_paths();
    int row_height = 48;
    for (const auto& path : paths) {
        auto* row = new RecentRow(path, scroll_->widget());
        row_height = row->sizeHint().height();
        row->setFixedHeight(row_height);
        rows_->addWidget(row);
        connect(row, &QAbstractButton::clicked, this, [this, path] { emit open_requested(path); });
    }
    const int count = static_cast<int>(paths.size());
    scroll_->setVisible(count > 0);
    clear_->setVisible(count > 0);
    empty_->setVisible(count == 0);
    const int spacing = rows_->spacing();
    scroll_->setMaximumHeight(qMax(0, qMin(count, 4) * (row_height + spacing) - spacing));
}

void RecentPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    panel_->setFixedWidth(qMax(0, qMin(340, width() - 24)));
}

QWidget* make_welcome_page(const QList<QAction*>& actions, QWidget* parent) {
    return new Welcome(actions, parent);
}

void paint_welcome(QWidget& widget, const QRect& area, const QList<QAction*>& actions, WelcomeSurface surface) {
    const int side = qMin(area.width(), area.height());
    if (side <= 0) {
        return;
    }
    const bool workspace = surface == WelcomeSurface::Workspace;
    const int size = workspace ? qMin(side, std::clamp(side * 2 / 5, 96, 340)) : qMin(144, side / 3);
    const int gap = workspace ? 36 : 24;
    const QString hint = workspace ? tx(Text::CommonOpenBanksPackagesOrTheGame) : QString();
    const QFontMetrics metrics = widget.fontMetrics();
    const int row_height = qMax(workspace ? 30 : 26, metrics.height() + (workspace ? 10 : 8));
    const int text_height = gap + (static_cast<int>(actions.size()) + !hint.isEmpty()) * row_height;
    const int margin = workspace ? 16 : 12;
    const int plus_width = metrics.horizontalAdvance(QStringLiteral(" + "));
    bool fits = size + text_height + 2 * margin <= area.height() &&
                metrics.horizontalAdvance(hint) + 2 * margin <= area.width();
    QList<ShortcutRow> rows;
    for (const auto* action : actions) {
        auto row = shortcut_row(*action);
        const int half_width = qMax(metrics.horizontalAdvance(row.label), row.key_width(metrics, plus_width));
        fits = fits && 2 * (half_width + margin) <= area.width();
        rows.push_back(std::move(row));
    }

    const QPalette palette = widget.palette();
    const QColor window = palette.color(QPalette::Window);
    const bool dark = window.lightness() < 128;
    const QColor ground = workspace ? window.darker(dark ? 128 : 108) : window;
    const int center = area.left() + area.width() / 2;
    const int top = area.top() + (area.height() - size - (fits ? text_height : 0)) / 2;
    QPainter painter(&widget);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    painter.drawPixmap(QRect(center - size / 2, top, size, size), watermark(ground, dark, surface));
    if (!fits) {
        return;
    }

    const QColor text = palette.color(QPalette::PlaceholderText);
    const QColor fill = dark ? window.lighter(125) : window.darker(104);
    const QColor border = dark ? window.lighter(160) : window.darker(118);
    int y = top + size + gap;
    for (const auto& row : rows) {
        painter.setPen(text);
        painter.drawText(QRect(area.left(), y, center - area.left() - 10, row_height),
                         Qt::AlignRight | Qt::AlignVCenter, row.label);
        int x = center + 10;
        for (qsizetype i = 0; i < row.keys.size(); ++i) {
            if (i > 0) {
                painter.drawText(QRect(x, y, plus_width, row_height), Qt::AlignCenter, QStringLiteral("+"));
                x += plus_width;
            }
            const auto& key = row.keys[i];
            const QRectF cap(x + 0.5, y + (row_height - metrics.height() - 4) / 2.0,
                             metrics.horizontalAdvance(key) + 12, metrics.height() + 4);
            painter.setPen(border);
            painter.setBrush(fill);
            painter.drawRoundedRect(cap, 3, 3);
            painter.setPen(text);
            painter.drawText(cap, Qt::AlignCenter, key);
            x += static_cast<int>(cap.width()) + 1;
        }
        y += row_height;
    }
    if (!hint.isEmpty()) {
        painter.setPen(text);
        painter.drawText(QRect(area.left(), y, area.width(), row_height), Qt::AlignCenter, hint);
    }
}

void forget_recent_path(const QString& path) {
    auto paths = recent_paths();
    remove_recent(paths, path);
    settings().setValue(kRecentKey, paths);
}

void remember_recent_path(const QString& path) {
    const auto absolute = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    auto paths = recent_paths();
    remove_recent(paths, absolute);
    paths.prepend(absolute);
    while (paths.size() > kRecentLimit) {
        paths.removeLast();
    }
    settings().setValue(kRecentKey, paths);
}
}  // namespace wq::gui
