#include "inspector.h"

#include "application.h"
#include "focus.h"
#include "gui_text.h"
#include "icons/icons.h"
#include "style.h"

#include "core/node_text.h"

#include <wwiser/wem.h>

#include <algorithm>

#include <QFormLayout>
#include <QFrame>

#include <QHBoxLayout>
#include <QLabel>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSettings>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

namespace wq::gui {
namespace {

constexpr int kSectionSpacing = 8;
constexpr int kPreferredColumnWidth = 320;
constexpr int kMaximumColumns = 3;

// Takes everything out of a layout; widgets are deleted, nested layouts too.
void empty_layout(QLayout& layout) {
    while (QLayoutItem* item = layout.takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        if (QLayout* nested = item->layout()) {
            empty_layout(*nested);
        }
        delete item;
    }
}

QLabel* selectable(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

}  // namespace

Inspector::Inspector(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(300);

    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(scroll_);

    body_ = new QWidget(scroll_);
    scroll_->setWidget(body_);
    content_ = new QVBoxLayout(body_);
    content_->setContentsMargins(4, 4, 8, 4);
    content_->setSpacing(8);
    scroll_->viewport()->installEventFilter(this);
}

void Inspector::clear() {
    hold_focus(*this);
    bands_.clear();
    finished_ = false;
    empty_layout(*content_);  // the widgets of a group go with it
    group_ = nullptr;
    group_header_ = nullptr;
    group_info_ = nullptr;
    rows_ = nullptr;
    columns_row_ = nullptr;
    columns_.clear();
    column_count_ = 1;
    groups_ = 0;
}

void Inspector::set_columns(int count) {
    column_count_ = std::max(1, count);
}

void Inspector::add_band(const QString& title, const QString& key) {
    group_ = nullptr;
    rows_ = nullptr;
    auto* toggle = new QToolButton(body_);
    toggle->setText(title);
    toggle->setObjectName(QStringLiteral("bandHeader"));
    toggle->setCursor(Qt::PointingHandCursor);
    toggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    toggle->setAutoRaise(true);
    toggle->setCheckable(true);
    const QString setting = QStringLiteral("properties/bands/") + key;
    toggle->setChecked(settings().value(setting, true).toBool());
    toggle->setArrowType(toggle->isChecked() ? Qt::DownArrow : Qt::RightArrow);
    auto* header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 0, 0);
    header->setSpacing(8);
    header->addWidget(toggle);
    auto* separator = new QFrame(body_);
    separator->setObjectName(QStringLiteral("bandSeparator"));
    separator->setFixedHeight(1);
    header->addWidget(separator, 1);
    auto* header_widget = new QWidget(body_);
    header_widget->setLayout(header);
    content_->addWidget(header_widget);
    auto* panel = new QWidget(body_);
    auto* panel_layout = new QVBoxLayout(panel);
    panel_layout->setContentsMargins(0, 0, 0, 0);
    panel_layout->setSpacing(kSectionSpacing);
    auto* row = new QHBoxLayout;
    row->setSpacing(kSectionSpacing);
    panel_layout->addLayout(row);
    content_->addWidget(panel);
    bands_.push_back({header_widget, panel, row});
    panel->setVisible(toggle->isChecked());
    connect(toggle, &QToolButton::toggled, panel, [panel, toggle, setting](bool open) {
        panel->setVisible(open);
        toggle->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        settings().setValue(setting, open);
    });
}

bool Inspector::eventFilter(QObject* watched, QEvent* event) {
    if (watched == scroll_->viewport() && event->type() == QEvent::Resize) {
        reflow_groups();
    }
    return QWidget::eventFilter(watched, event);
}

void Inspector::reflow_groups() {
    if (!finished_) {
        return;
    }
    const auto margins = content_->contentsMargins();
    const int available = std::max(0, scroll_->viewport()->width() - margins.left() - margins.right());
    for (auto& band : bands_) {
        reflow_band(band, available);
    }
}

void Inspector::reflow_band(Band& band, int available) {
    if (band.groups.empty()) {
        return;
    }
    int preferred = kPreferredColumnWidth;
    for (auto* group : band.groups) {
        preferred = std::max(preferred, group->minimumSizeHint().width());
    }
    const int max_columns = std::min(kMaximumColumns, static_cast<int>(band.groups.size()));
    const int count = std::clamp((available + kSectionSpacing) / (preferred + kSectionSpacing), 1, max_columns);
    if (count == band.column_count) {
        return;
    }
    band.column_count = count;
    for (auto* group : band.groups) {
        band.row->removeWidget(group);
    }
    while (auto* item = band.row->takeAt(0)) {
        delete item;
    }
    std::vector<QVBoxLayout*> columns;
    std::vector<int> heights(count, 0);
    for (int i = 0; i < count; ++i) {
        auto* column = new QVBoxLayout;
        column->setSpacing(kSectionSpacing);
        band.row->addLayout(column, 1);
        columns.push_back(column);
    }
    const int column_width = (available - (count - 1) * kSectionSpacing) / count;
    for (auto* group : band.groups) {
        const auto shortest = std::ranges::min_element(heights);
        columns[shortest - heights.begin()]->addWidget(group);
        const int height = group->heightForWidth(column_width);
        *shortest += (height >= 0 ? height : group->sizeHint().height()) + kSectionSpacing;
    }
    for (auto* column : columns) {
        column->addStretch();
    }
}

QVBoxLayout* Inspector::section_container() const {
    return bands_.empty() ? content_ : static_cast<QVBoxLayout*>(bands_.back().panel->layout());
}

QVBoxLayout* Inspector::target() {
    return group_ ? static_cast<QVBoxLayout*>(group_->layout()) : section_container();
}

void Inspector::set_title(const QString& title, const QString& subtitle) {
    group_ = nullptr;
    rows_ = nullptr;
    auto* label = selectable(title, body_);
    label->setObjectName(QStringLiteral("title"));
    content_->addWidget(label);
    if (!subtitle.isEmpty()) {
        auto* sub = selectable(subtitle, body_);
        sub->setObjectName(QStringLiteral("muted"));
        content_->addWidget(sub);
    }
}

void Inspector::add_section(const QString& title) {
    group_ = new QFrame(body_);
    group_->setObjectName(QStringLiteral("inspectorCard"));
    group_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    auto* layout = new QVBoxLayout(group_);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(4);
    group_header_ = new QHBoxLayout;
    group_info_ = nullptr;
    auto* caption = new QLabel(title, group_);
    caption->setObjectName(QStringLiteral("muted"));
    group_header_->addWidget(caption);
    group_header_->addStretch();
    layout->addLayout(group_header_);
    if (!bands_.empty()) {
        auto& band = bands_.back();
        band.groups.push_back(group_);
        band.row->addWidget(group_);
    } else if (column_count_ > 1) {
        if (!columns_row_) {
            columns_row_ = new QHBoxLayout();
            columns_row_->setSpacing(8);
            for (int i = 0; i < column_count_; ++i) {
                auto* column = new QVBoxLayout();
                column->setSpacing(8);
                columns_row_->addLayout(column, 1);
                columns_.push_back(column);
            }
            content_->addLayout(columns_row_);
        }
        columns_[static_cast<std::size_t>(groups_ % column_count_)]->addWidget(group_);
    } else {
        content_->addWidget(group_);
    }
    ++groups_;
    rows_ = nullptr;
}

QFormLayout* Inspector::rows() {
    if (!rows_) {
        rows_ = new QFormLayout();
        rows_->setRowWrapPolicy(QFormLayout::WrapLongRows);
        rows_->setLabelAlignment(Qt::AlignLeft);
        rows_->setHorizontalSpacing(12);
        rows_->setVerticalSpacing(2);
        rows_->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        target()->addLayout(rows_);
    }
    return rows_;
}

QLabel* Inspector::add_row(const QString& label, const QString& value, bool mono) {
    auto* name = new QLabel(label, body_);
    name->setObjectName(QStringLiteral("muted"));
    auto* text = selectable(value, body_);
    if (mono) {
        text->setFont(mono_font());
    }
    rows()->addRow(name, text);
    return text;
}

QLabel* Inspector::add_row(const QString& label, QWidget* widget) {
    auto* name = new QLabel(label, body_);
    name->setObjectName(QStringLiteral("muted"));
    widget->setParent(body_);
    rows()->addRow(name, widget);
    return name;
}

QLabel* Inspector::add_text(const QString& text, const QString& style) {
    auto* label = selectable(text, body_);
    label->setObjectName(style);
    target()->addWidget(label);
    rows_ = nullptr;
    return label;
}

void Inspector::add_hint(const QString& text) {
    if (!group_) {
        add_text(text, QStringLiteral("hint"));
        return;
    }
    if (!group_info_) {
        group_info_ = new QToolButton(group_);
        auto* info = group_info_;
        info->setObjectName(QStringLiteral("section-info"));
        info->setIcon(icons::get(QStringLiteral("info")));
        info->setAutoRaise(true);
        info->setFixedSize(20, 20);
        group_header_->addWidget(info);
        connect(info, &QToolButton::clicked, info,
                [info] { QToolTip::showText(info->mapToGlobal(QPoint(0, info->height())), info->toolTip(), info); });
    }
    const auto previous = group_info_->toolTip();
    const auto hint = previous.isEmpty() ? text : previous + QStringLiteral("\n\n") + text;
    group_info_->setAccessibleName(hint);
    group_info_->setToolTip(hint);
}

void Inspector::add_widget(QWidget* widget, bool in_group) {
    if (!in_group) {
        group_ = nullptr;
    }
    rows_ = nullptr;
    widget->setParent(body_);
    target()->addWidget(widget);
}

void Inspector::add_wem_rows(std::span<const std::uint8_t> bytes, bool start_only) {
    const auto info = wwiser::read_wem_info(bytes);
    const QString size = QString::fromStdString(wq::size_text(bytes.size()));
    if (!info) {
        add_row(tx(Text::CommonFormat), tx(Text::InspectorNotARIFFWem));
        add_row(tx(Text::CommonSize), size);
        return;
    }
    add_row(tx(Text::CommonCodec),
            QString::fromUtf8(info->codec().data(), static_cast<qsizetype>(info->codec().size())));
    add_row(tx(Text::InspectorChannels), QString::number(info->channels));
    add_row(tx(Text::InspectorSampleRate), tx(Text::CommonHz).arg(info->sample_rate));
    if (const auto seconds = info->seconds()) {
        add_row(tx(Text::InspectorDuration), tx(Text::InspectorSeconds)
                                                 .arg(info->exact_length() ? QString() : QStringLiteral("≈ "))
                                                 .arg(*seconds, 0, 'f', 2));
    }
    add_row(tx(Text::CommonSize), start_only ? tx(Text::InspectorStartOnly).arg(size) : size);
}

void Inspector::finish() {
    if (finished_) {
        return;
    }
    finished_ = true;
    for (auto& band : bands_) {
        if (band.groups.empty() && band.panel->layout()->count() == 1) {
            band.header->hide();
            band.panel->hide();
        }
    }
    reflow_groups();
    for (auto* column : columns_) {
        column->addStretch();
    }
    content_->addStretch();
}

}  // namespace wq::gui
