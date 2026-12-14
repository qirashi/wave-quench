#include "progress_window.h"

#include "busy_bar.h"
#include "gui_text.h"
#include "title_bar.h"

#include <QCloseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

namespace wq::gui {
namespace {

constexpr int kWidth = 420;
constexpr int kBarHeight = 8;

}  // namespace

ProgressWindow::ProgressWindow(const QString& title, const QString& text, QWidget* parent, std::function<void()> stop)
    : QDialog(parent), stop_(std::move(stop)) {
    setWindowTitle(title);
    setWindowModality(Qt::WindowModal);

    text_ = new QLabel(text, this);
    text_->setMinimumWidth(1);  // a long text is cut, the window stays the same
    percent_ = new QLabel(this);
    percent_->setObjectName(QStringLiteral("muted"));
    auto* line = new QHBoxLayout;
    line->addWidget(text_, 1);
    line->addWidget(percent_);

    bar_ = new QProgressBar(this);
    bar_->setTextVisible(false);
    bar_->setFixedHeight(kBarHeight);
    busy_ = new BusyBar(this);
    busy_->setMinimumSize(0, kBarHeight);
    busy_->setMaximumSize(QWIDGETSIZE_MAX, kBarHeight);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(16, 12, 16, 16);
    content->setSpacing(10);
    content->addLayout(line);
    content->addWidget(bar_);
    content->addWidget(busy_);
    if (stop_) {
        stop_button_ = localized(new QPushButton(this), Text::CommonStop);
        connect(stop_button_, &QPushButton::clicked, this, &ProgressWindow::request_stop);
        auto* buttons = new QHBoxLayout;
        buttons->addStretch();
        buttons->addWidget(stop_button_);
        content->addLayout(buttons);
    }

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(install_title_bar(this));
    outer->addLayout(content);
    setFixedWidth(kWidth);
    set_progress(0, 0);
}

void ProgressWindow::set_text(const QString& text) {
    if (!stopping_) {
        text_->setText(text);
    }
}

void ProgressWindow::set_progress(qint64 done, qint64 total) {
    const bool known = total > 0;
    bar_->setVisible(known);
    busy_->setVisible(!known);
    percent_->setVisible(known);
    if (!known) {
        return;
    }
    // QProgressBar counts in int: the steps are scaled to a thousand.
    constexpr int kSteps = 1000;
    bar_->setRange(0, kSteps);
    bar_->setValue(static_cast<int>(std::min(done, total) * kSteps / total));
    percent_->setText(QStringLiteral("%1%").arg(std::min(done, total) * 100 / total));
}

void ProgressWindow::request_stop() {
    if (!stop_ || stopping_) {
        return;
    }
    stopping_ = true;
    text_->setText(tx(Text::CommonStoppingTheFilesAlreadyInWork));
    stop_button_->setEnabled(false);
    stop_();
}

void ProgressWindow::finish() {
    finished_ = true;
    close();
}

void ProgressWindow::closeEvent(QCloseEvent* event) {
    if (!finished_) {
        event->ignore();
        request_stop();
        return;
    }
    QDialog::closeEvent(event);
}

void ProgressWindow::reject() {
    request_stop();  // Esc and the close button of the title bar
}

}  // namespace wq::gui
