#include "problems_view.h"

#include "blocks.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>

namespace wq::gui {

ProblemsView::ProblemsView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    retry_ = localized(new QPushButton(this), Text::ProblemsRetry);
    auto* header = new QHBoxLayout;
    header->addStretch();
    header->addWidget(retry_);

    empty_ = localized(new QLabel(this), Text::ProblemsEmpty);
    empty_->setAlignment(Qt::AlignCenter);
    list_ = new QTreeWidget(this);
    bind_ui_text(list_, [this] { list_->setHeaderLabels({tx(Text::CommonFile), tx(Text::ProblemsReason)}); });
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setColumnWidth(0, 170);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    layout->addLayout(header);
    layout->addWidget(empty_, 1);
    layout->addWidget(list_block(list_, this), 1);

    connect(retry_, &QPushButton::clicked, &session_, &Session::retry_load_problems);
    connect(&session_, &Session::load_problems_changed, this, &ProblemsView::refresh);
    connect(&session_, &Session::busy_changed, this,
            [this](bool busy) { retry_->setEnabled(!busy && !session_.load_problems().empty()); });
    refresh();
}

void ProblemsView::refresh() {
    const auto& problems = session_.load_problems();
    const bool empty = problems.empty();
    empty_->setVisible(empty);
    retry_->setVisible(!empty);
    retry_->setEnabled(!empty && !session_.busy());
    list_->parentWidget()->setVisible(!empty);
    list_->clear();
    for (const auto& [key, problem] : problems) {
        const auto file = qs(problem.input.file);
        const auto reason = qs(problem.reason);
        auto* item = new QTreeWidgetItem(list_, {qs(problem.input.file.filename()), reason});
        const auto location =
            key.entry
                ? tx(Text::ProblemsPackedFile).arg(file, qs(key.path)).arg(key.entry->first).arg(key.entry->second)
                : file;
        item->setToolTip(0, location);
        item->setToolTip(1, reason);
    }
}

}  // namespace wq::gui
