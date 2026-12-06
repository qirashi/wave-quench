#include "inspector.h"

#include "focus.h"
#include "gui_text.h"
#include "style.h"

#include "core/node_text.h"

#include <wwiser/wem.h>

#include <algorithm>

#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>

namespace wq::gui {
namespace {

// Takes everything out of a layout; widgets are deleted, nested layouts too.
void empty_layout(QLayout& layout) {
    while (QLayoutItem* item = layout.takeAt(0)) {
        if (QWidget* widget = item->widget()) {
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

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(scroll);

    body_ = new QWidget(scroll);
    scroll->setWidget(body_);
    content_ = new QVBoxLayout(body_);
    content_->setContentsMargins(4, 4, 8, 4);
    content_->setSpacing(8);
}

void Inspector::clear() {
    hold_focus(*this);
    empty_layout(*content_);  // the widgets of a group go with it
    group_ = nullptr;
    rows_ = nullptr;
    columns_row_ = nullptr;
    columns_.clear();
    column_count_ = 1;
    groups_ = 0;
}

void Inspector::set_columns(int count) {
    column_count_ = std::max(1, count);
}

QVBoxLayout* Inspector::target() {
    return group_ ? static_cast<QVBoxLayout*>(group_->layout()) : content_;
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
    group_ = new QGroupBox(title, body_);
    auto* layout = new QVBoxLayout(group_);
    layout->setContentsMargins(10, 0, 10, 8);
    layout->setSpacing(6);
    if (column_count_ > 1) {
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
        rows_->setLabelAlignment(Qt::AlignLeft);
        rows_->setHorizontalSpacing(12);
        rows_->setVerticalSpacing(4);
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

void Inspector::add_row(const QString& label, QWidget* widget) {
    auto* name = new QLabel(label, body_);
    name->setObjectName(QStringLiteral("muted"));
    widget->setParent(body_);
    rows()->addRow(name, widget);
}

QLabel* Inspector::add_text(const QString& text, const QString& style) {
    auto* label = selectable(text, body_);
    label->setObjectName(style);
    target()->addWidget(label);
    rows_ = nullptr;
    return label;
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
    for (auto* column : columns_) {
        column->addStretch();
    }
    content_->addStretch();
}

}  // namespace wq::gui
