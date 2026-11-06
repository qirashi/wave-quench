#include "log_view.hpp"

#include "blocks.hpp"
#include "style.hpp"

#include <QCheckBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTime>
#include <QVBoxLayout>

namespace wwgui {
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
    auto* header = new QWidget(this);
    auto* title = new QLabel(tr("Лог"), header);
    title->setObjectName(QStringLiteral("sectionTitle"));
    counter_ = new QLabel(header);
    counter_->setObjectName(QStringLiteral("warning"));
    only_problems_ = new QCheckBox(tr("Только предупреждения и ошибки"), header);
    auto* clear_button = new QPushButton(tr("Очистить"), header);

    auto* header_layout = new QHBoxLayout(header);
    header_layout->setContentsMargins(4, 0, 0, 0);
    header_layout->addWidget(title);
    header_layout->addWidget(counter_);
    header_layout->addStretch();
    header_layout->addWidget(only_problems_);
    header_layout->addWidget(clear_button);

    text_ = new QPlainTextEdit(this);
    text_->setReadOnly(true);
    text_->setFont(monoFont());
    text_->setMaximumBlockCount(kMaxEntries);
    text_->setFrameShape(QFrame::NoFrame);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addWidget(header);
    layout->addWidget(text_block(text_, this));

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
    if (level >= wwiser::LogLevel::Warning) {
        ++problems_;
        counter_->setText(tr("⚠ %1").arg(problems_));
        emit problems_changed(problems_);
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
    problems_ = 0;
    counter_->clear();
    emit problems_changed(0);
}

}  // namespace wwgui
