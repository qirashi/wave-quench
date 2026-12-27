#include "welcome_page.h"

#include "application.h"
#include "gui_text.h"
#include "name_base_store.h"
#include "qt_text.h"

#include "core/mod_project.h"
#include "core/name_bases.h"
#include "i18n/language.h"
#include "icons/icons.h"

#include <QAbstractButton>
#include <QAction>
#include <QBoxLayout>
#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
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

class BaseRow final : public QWidget {
public:
    BaseRow(const QString& name, const QString& subtitle, const QString& tooltip, bool enabled, QWidget* parent)
        : QWidget(parent) {
        setAttribute(Qt::WA_Hover);
        setCursor(Qt::PointingHandCursor);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setToolTip(tooltip);
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(10, 4, 10, 4);
        layout->setSpacing(8);
        check_ = new QCheckBox(this);
        check_->setChecked(enabled);
        check_->setAccessibleName(name);
        check_->setCursor(Qt::PointingHandCursor);
        layout->addWidget(check_, 0, Qt::AlignVCenter);
        auto* labels = new QVBoxLayout;
        labels->setContentsMargins(0, 0, 0, 0);
        labels->setSpacing(0);
        auto* title = new QLabel(name, this);
        title->setTextFormat(Qt::PlainText);
        title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        labels->addWidget(title);
        if (!subtitle.isEmpty()) {
            auto* note = new QLabel(subtitle, this);
            note->setObjectName(QStringLiteral("muted"));
            note->setTextFormat(Qt::PlainText);
            note->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            labels->addWidget(note);
        }
        layout->addLayout(labels, 1);
    }

    QCheckBox* checkbox() const noexcept { return check_; }
    QSize sizeHint() const override { return {0, qMax(40, fontMetrics().height() * 2 + 12)}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const auto window = palette().color(QPalette::Window);
        const bool dark = window.lightness() < 128;
        const QColor base = dark ? window.darker(125) : window.darker(104);
        const QColor fill = underMouse() ? (dark ? base.lighter(110) : base.darker(103)) : base;
        p.setBrush(fill);
        p.setPen(dark ? window.lighter(145) : window.darker(118));
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && rect().contains(event->pos())) {
            check_->click();
        }
        QWidget::mouseReleaseEvent(event);
    }

private:
    QCheckBox* check_ = nullptr;
};

QScrollArea* make_column_scroll(QWidget* parent, QVBoxLayout*& rows_out) {
    auto* scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    scroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    auto* rows = new QWidget;
    rows->setAutoFillBackground(false);
    rows_out = new QVBoxLayout(rows);
    rows_out->setContentsMargins(0, 0, 0, 0);
    rows_out->setSpacing(6);
    rows_out->setAlignment(Qt::AlignTop);
    scroll->setWidget(rows);
    return scroll;
}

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

    columns_host_ = new QWidget(this);
    columns_host_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    columns_layout_ = new QBoxLayout(QBoxLayout::LeftToRight, columns_host_);
    columns_layout_->setContentsMargins(0, 0, 0, 0);
    columns_layout_->setSpacing(16);

    recent_panel_ = new QWidget(columns_host_);
    recent_panel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* recent_column = new QVBoxLayout(recent_panel_);
    recent_column->setContentsMargins(0, 0, 0, 0);
    recent_column->setSpacing(6);
    auto* recent_heading = new QHBoxLayout;
    recent_heading->setContentsMargins(2, 0, 2, 0);
    auto* recent_title = localized(new QLabel(recent_panel_), Text::WelcomeRecent);
    recent_title->setObjectName(QStringLiteral("muted"));
    recent_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    recent_heading->addWidget(recent_title, 1);
    clear_ = new QToolButton(recent_panel_);
    clear_->setIcon(icons::get(QStringLiteral("delete")));
    clear_->setIconSize(QSize(16, 16));
    clear_->setAutoRaise(true);
    clear_->setCursor(Qt::PointingHandCursor);
    localized(clear_, Text::WelcomeClearRecent, &QWidget::setToolTip);
    localized(clear_, Text::WelcomeClearRecent, &QWidget::setAccessibleName);
    recent_heading->addWidget(clear_);
    recent_column->addLayout(recent_heading);
    empty_ = localized(new QLabel(recent_panel_), Text::WelcomeNoRecent);
    empty_->setObjectName(QStringLiteral("muted"));
    empty_->setWordWrap(true);
    recent_column->addWidget(empty_);
    scroll_ = make_column_scroll(recent_panel_, rows_);
    recent_column->addWidget(scroll_);
    recent_column->addStretch(1);
    columns_layout_->addWidget(recent_panel_, 0, Qt::AlignTop);

    bases_panel_ = new QWidget(columns_host_);
    bases_panel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    auto* bases_column = new QVBoxLayout(bases_panel_);
    bases_column->setContentsMargins(0, 0, 0, 0);
    bases_column->setSpacing(6);
    auto* bases_heading = new QHBoxLayout;
    bases_heading->setContentsMargins(2, 0, 2, 0);
    auto* bases_title = localized(new QLabel(bases_panel_), Text::NameBasesNameBases);
    bases_title->setObjectName(QStringLiteral("muted"));
    bases_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bases_heading->addWidget(bases_title, 1);
    manage_bases_ = new QToolButton(bases_panel_);
    manage_bases_->setIcon(icons::get(QStringLiteral("settings")));
    manage_bases_->setIconSize(QSize(16, 16));
    manage_bases_->setAutoRaise(true);
    manage_bases_->setCursor(Qt::PointingHandCursor);
    localized(manage_bases_, Text::NameBasesManageHint, &QWidget::setToolTip);
    localized(manage_bases_, Text::NameBasesManageHint, &QWidget::setAccessibleName);
    bases_heading->addWidget(manage_bases_);
    bases_column->addLayout(bases_heading);
    bases_empty_ = localized(new QLabel(bases_panel_), Text::NameBasesNoBasesAddWqnFiles);
    bases_empty_->setObjectName(QStringLiteral("muted"));
    bases_empty_->setWordWrap(true);
    bases_column->addWidget(bases_empty_);
    bases_scroll_ = make_column_scroll(bases_panel_, bases_rows_);
    bases_column->addWidget(bases_scroll_);
    bases_column->addStretch(1);
    columns_layout_->addWidget(bases_panel_, 0, Qt::AlignTop);

    layout->addWidget(columns_host_, 0, Qt::AlignHCenter);
    layout->addStretch(1);
    connect(clear_, &QToolButton::clicked, this, [this] {
        settings().remove(kRecentKey);
        refresh();
    });
    connect(manage_bases_, &QToolButton::clicked, this, &RecentPage::name_bases_requested);
    bind_ui_text(this, [this] { refresh(); });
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
    recent_row_height_ = 48;
    for (const auto& path : paths) {
        auto* row = new RecentRow(path, scroll_->widget());
        recent_row_height_ = row->sizeHint().height();
        row->setFixedHeight(recent_row_height_);
        rows_->addWidget(row);
        connect(row, &QAbstractButton::clicked, this, [this, path] { emit open_requested(path); });
    }
    const int recent_count = static_cast<int>(paths.size());
    scroll_->setVisible(recent_count > 0);
    clear_->setVisible(recent_count > 0);
    empty_->setVisible(recent_count == 0);

    while (auto* item = bases_rows_->takeAt(0)) {
        auto* widget = item->widget();
        widget->hide();
        widget->deleteLater();
        delete item;
    }
    const std::string_view language = i18n::code(ui_language());
    const auto bases = list_name_bases();
    base_row_height_ = 40;
    for (const auto& entry : bases) {
        QString name = qs(entry.file.stem());
        QString description;
        try {
            const auto header = read_name_base_header(entry.file);
            if (const auto localized_name = header.name.in(language); !localized_name.empty()) {
                name = qs(localized_name);
            }
            description = qs(header.title.in(language));
        } catch (...) {
        }
        QString subtitle = description.isEmpty() ? qs(entry.file.filename()) : description;
        if (entry.updated) {
            subtitle += QStringLiteral(" · %1").arg(tx(Text::NameBasesUpdatedTag));
        }
        QString tooltip = QDir::toNativeSeparators(qs(entry.file));
        if (!description.isEmpty()) {
            tooltip += QLatin1Char('\n') + description;
        }
        auto* row = new BaseRow(name, subtitle, tooltip, base_enabled(entry.key), bases_scroll_->widget());
        base_row_height_ = row->sizeHint().height();
        row->setFixedHeight(base_row_height_);
        bases_rows_->addWidget(row);
        connect(row->checkbox(), &QCheckBox::toggled, this, [this, key = entry.key](bool enabled) {
            set_base_enabled(key, enabled);
            emit bases_changed();
        });
    }
    const int base_count = static_cast<int>(bases.size());
    bases_scroll_->setVisible(base_count > 0);
    bases_empty_->setVisible(base_count == 0);
    update_columns_layout();
}

void RecentPage::update_columns_layout() {
    const bool side_by_side = width() >= 560;
    columns_layout_->setDirection(side_by_side ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom);
    columns_layout_->setSpacing(side_by_side ? 16 : 12);
    const int column_width = side_by_side ? qMax(0, qMin(340, (width() - 40) / 2)) : qMax(0, qMin(340, width() - 24));
    recent_panel_->setFixedWidth(column_width);
    bases_panel_->setFixedWidth(column_width);
    const int recent_count = rows_->count();
    const int recent_spacing = rows_->spacing();
    const int recent_max =
        side_by_side ? qMax(0, qMin(recent_count, 4) * (recent_row_height_ + recent_spacing) - recent_spacing)
                     : qMax(0, qMin(recent_count, 3) * (recent_row_height_ + recent_spacing) - recent_spacing);
    scroll_->setMaximumHeight(recent_max);
    const int max_height = side_by_side ? qMax(4 * (recent_row_height_ + recent_spacing) - recent_spacing, 180) : 150;
    const int base_count = bases_rows_->count();
    const int base_spacing = bases_rows_->spacing();
    const int base_natural = qMax(0, base_count * (base_row_height_ + base_spacing) - base_spacing);
    bases_scroll_->setMaximumHeight(qMin(base_natural, max_height));
}

void RecentPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    update_columns_layout();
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
