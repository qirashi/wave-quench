#include "log_view.h"

#include "blocks.h"
#include "gui_text.h"
#include "style.h"

#include <QCheckBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTime>
#include <QVBoxLayout>

namespace wq::gui {
namespace {

constexpr int kMaxEntries = 20000;

QColor level_color(wwiser::LogLevel level) {
    switch (level) {
        case wwiser::LogLevel::Warning: return colors::modified();
        case wwiser::LogLevel::Error: return colors::error();
        default: return colors::muted();
    }
}

}  // namespace

LogView::LogView(QWidget* parent) : QWidget(parent) {
    only_problems_ = localized(new QCheckBox(this), Text::LogWarningsAndErrorsOnly);
    auto* clear_button = localized(new QPushButton(this), Text::LogClear);

    auto* controls = new QHBoxLayout();
    controls->addStretch();
    controls->addWidget(only_problems_);
    controls->addWidget(clear_button);

    text_ = new QPlainTextEdit(this);
    text_->setReadOnly(true);
    text_->setFont(mono_font());
    text_->setMaximumBlockCount(kMaxEntries);
    text_->setFrameShape(QFrame::NoFrame);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(text_block(text_, this), 1);
    layout->addLayout(controls);

    connect(only_problems_, &QCheckBox::toggled, this, &LogView::refill);
    connect(clear_button, &QPushButton::clicked, this, &LogView::clear);
}

bool LogView::shown(const Entry& entry) const {
    return !only_problems_->isChecked() || entry.level >= wwiser::LogLevel::Warning;
}

void LogView::append(const Entry& entry) {
    const QString line = QStringLiteral("<span style=\"color:%1\">%2</span>")
                             .arg(level_color(entry.level).name(), entry.text.toHtmlEscaped());
    text_->appendHtml(line);
}

void LogView::add(wwiser::LogLevel level, const QString& text) {
    Entry entry{level, QTime::currentTime().toString(QStringLiteral("HH:mm:ss  ")) + text};
    if (entries_.size() >= kMaxEntries) {
        entries_.removeFirst();
    }
    entries_.push_back(entry);
    if (shown(entry)) {
        append(entry);
    }
}

void LogView::changeEvent(QEvent* event) {
    if (event->type() == QEvent::PaletteChange) {
        refill();  // the colors of the levels follow the scheme
    }
    QWidget::changeEvent(event);
}

void LogView::refill() {
    text_->clear();
    for (const Entry& entry : entries_) {
        if (shown(entry)) {
            append(entry);
        }
    }
    text_->verticalScrollBar()->setValue(text_->verticalScrollBar()->maximum());
}

void LogView::clear() {
    entries_.clear();
    text_->clear();
}

}  // namespace wq::gui
