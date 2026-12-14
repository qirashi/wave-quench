#include "event_search_dialog.h"

#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "session.h"
#include "title_bar.h"

#include <wwiser/parser.h>

#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace wq::gui {

// The index and what went wrong while building it, for the log.
struct BuiltIndex {
    std::shared_ptr<const wq::EventIndex> index;
    std::vector<std::string> warnings;
};

namespace {

const QString kFolderKind = QStringLiteral("event-search");
constexpr std::size_t kShown = 2000;
constexpr int kEventRole = Qt::UserRole;

enum Column { EventColumn, IdColumn, BankColumn, LanguageColumn, Columns };

QLabel* muted_label(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("muted"));
    label->setWordWrap(true);
    return label;
}

// "Ru/AB_VO.bnk", "ambient.bnk · в ambient.pck", "… · нет в папке".
QString bank_text(const wq::EventIndex& index, const wq::IndexedBank& bank) {
    QString text = QDir::toNativeSeparators(qs(bank.file.lexically_relative(index.folder())));
    if (!bank.exists) {
        text += QStringLiteral(" · ") + (bank.package.empty()
                                             ? tx(Text::EventSearchNotInFolder)
                                             : tx(Text::EventSearchInPackage).arg(qs(bank.package.filename())));
    }
    return text;
}

}  // namespace

EventSearchDialog::EventSearchDialog(Session& session, const QString& folder, QWidget* parent)
    : QDialog(parent), session_(session) {
    setWindowTitle(tx(Text::EventSearchTitle));
    resize(860, 560);

    folder_edit_ = new QLineEdit(this);
    folder_edit_->setReadOnly(true);
    auto* browse = localized(new QPushButton(this), Text::CommonBrowse);
    auto* folder_row = new QHBoxLayout;
    folder_row->addWidget(localized(new QLabel(this), Text::EventSearchFolder));
    folder_row->addWidget(folder_edit_, 1);
    folder_row->addWidget(browse);

    query_ = new QLineEdit(this);
    localized(query_, Text::EventSearchPlaceholder, &QLineEdit::setPlaceholderText);
    query_->setClearButtonEnabled(true);
    absent_ = localized(new QCheckBox(this), Text::EventSearchAbsent);
    localized(absent_, Text::EventSearchAbsentTip, &QWidget::setToolTip);
    auto* query_row = new QHBoxLayout;
    query_row->addWidget(query_, 1);
    query_row->addWidget(absent_);

    list_ = new QTreeWidget(this);
    list_->setColumnCount(Columns);
    bind_ui_text(list_, [this] {
        list_->setHeaderLabels(
            {tx(Text::EventSearchEvent), tx(Text::CommonID), tx(Text::CommonBank), tx(Text::CommonLanguage)});
    });
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(EventColumn, QHeaderView::Stretch);
    for (const int column : {IdColumn, BankColumn, LanguageColumn}) {
        list_->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }

    status_ = muted_label({}, this);
    open_ = localized(new QPushButton(this), Text::EventSearchOpen);
    localized(open_, Text::EventSearchOpenTip, &QWidget::setToolTip);
    open_->setEnabled(false);
    auto* close = localized(new QPushButton(this), Text::CommonClose);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(status_, 1);
    buttons->addWidget(open_);
    buttons->addWidget(close);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(12, 10, 12, 12);
    content->setSpacing(10);
    content->addWidget(muted_label(tx(Text::EventSearchNote), this));
    content->addLayout(folder_row);
    content->addLayout(query_row);
    content->addWidget(list_, 1);
    content->addLayout(buttons);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(install_title_bar(this));
    outer->addLayout(content, 1);
    remember_geometry(this, QStringLiteral("event-search"));

    filter_timer_ = new QTimer(this);
    filter_timer_->setSingleShot(true);
    filter_timer_->setInterval(200);
    connect(filter_timer_, &QTimer::timeout, this, &EventSearchDialog::fill);
    connect(query_, &QLineEdit::textChanged, filter_timer_, qOverload<>(&QTimer::start));
    connect(absent_, &QCheckBox::toggled, this, &EventSearchDialog::fill);
    connect(browse, &QPushButton::clicked, this, &EventSearchDialog::choose_folder);
    connect(list_, &QTreeWidget::itemSelectionChanged, this, [this] { open_->setEnabled(!selected_events().empty()); });
    connect(list_, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem* item) { open_banks({item->data(EventColumn, kEventRole).value<std::size_t>()}); });
    connect(open_, &QPushButton::clicked, this, [this] { open_banks(selected_events()); });
    connect(close, &QPushButton::clicked, this, &QDialog::close);

    set_folder(folder.isEmpty() ? last_folder(kFolderKind) : folder);
}

EventSearchDialog::~EventSearchDialog() {
    if (watcher_) {
        watcher_->waitForFinished();
    }
}

void EventSearchDialog::set_folder(const QString& folder) {
    if (folder.isEmpty() || (QDir(folder) == QDir(folder_) && (index_ || watcher_))) {
        return;
    }
    folder_ = folder;
    folder_edit_->setText(QDir::toNativeSeparators(folder));
    build_index();
}

void EventSearchDialog::choose_folder() {
    const QString folder = QFileDialog::getExistingDirectory(this, tx(Text::EventSearchChooseFolder), folder_);
    if (!folder.isEmpty()) {
        remember_folder(kFolderKind, folder);
        set_folder(folder);
    }
}

// On a worker; a new folder chosen meanwhile is read after this one.
void EventSearchDialog::build_index() {
    if (watcher_) {
        return;  // index_built() starts again for the new folder
    }
    index_.reset();
    list_->clear();
    status_->setText(tx(Text::EventSearchReading));
    open_->setEnabled(false);
    watcher_ = std::make_unique<QFutureWatcher<std::shared_ptr<BuiltIndex>>>();
    connect(watcher_.get(), &QFutureWatcherBase::finished, this, &EventSearchDialog::index_built);
    watcher_->setFuture(QtConcurrent::run([folder = to_path(folder_)] {
        auto built = std::make_shared<BuiltIndex>();
        std::mutex mutex;
        const wwiser::Logger logger = [&](wwiser::LogLevel, std::string_view text) {
            const std::lock_guard lock(mutex);
            built->warnings.emplace_back(text);
        };
        built->index = std::make_shared<const wq::EventIndex>(wq::EventIndex::build(folder, logger));
        return built;
    }));
}

void EventSearchDialog::index_built() {
    const auto built = watcher_->result();
    watcher_.reset();
    for (const auto& warning : built->warnings) {
        session_.log(wwiser::LogLevel::Warning, qs(warning));
    }
    if (built->index->folder() != to_path(folder_).lexically_normal()) {
        build_index();  // another folder was chosen meanwhile
        return;
    }
    index_ = built->index;
    fill();
}

void EventSearchDialog::fill() {
    list_->clear();
    open_->setEnabled(false);
    if (!index_) {
        return;
    }
    if (index_->events().empty()) {
        status_->setText(tx(Text::EventSearchNoReports));
        return;
    }
    const QString summary =
        tx(Text::EventSearchIndexed).arg(index_->events().size()).arg(index_->banks().size()).arg(index_->reports());
    const auto text = query_->text().trimmed().toStdString();
    if (text.empty()) {
        status_->setText(summary);
        return;
    }
    const bool absent = absent_->isChecked();
    const auto hits = index_->find(text, kShown, absent);
    QList<QTreeWidgetItem*> items;
    for (const auto hit : hits) {
        const auto& event = index_->events()[hit];
        const auto& bank = index_->banks()[event.bank];
        auto* item = new QTreeWidgetItem;
        item->setText(EventColumn, qs(event.name));
        item->setText(IdColumn, QString::number(event.id));
        item->setText(BankColumn, bank_text(*index_, bank));
        item->setToolTip(BankColumn, QDir::toNativeSeparators(qs(bank.file)));
        item->setText(LanguageColumn, qs(bank.language));
        item->setData(EventColumn, kEventRole, QVariant::fromValue(hit));
        if (!index_->can_open(bank)) {
            item->setFlags(item->flags() & ~Qt::ItemIsSelectable);
            item->setForeground(EventColumn, list_->palette().brush(QPalette::Disabled, QPalette::Text));
        }
        items.append(item);
    }
    list_->addTopLevelItems(items);

    QString found = hits.size() >= kShown ? tx(Text::EventSearchFoundFirst).arg(kShown)
                                          : tx(Text::EventSearchFound).arg(hits.size());
    if (!absent && hits.size() < kShown) {
        if (const auto more = index_->find(text, kShown, true).size() - hits.size(); more != 0) {
            found += tx(Text::EventSearchMoreAbsent).arg(more);
        }
    }
    status_->setText(found + QStringLiteral(" · ") + summary);
}

std::vector<std::size_t> EventSearchDialog::selected_events() const {
    std::vector<std::size_t> events;
    for (const auto* item : list_->selectedItems()) {
        events.push_back(item->data(EventColumn, kEventRole).value<std::size_t>());
    }
    return events;
}

void EventSearchDialog::open_banks(const std::vector<std::size_t>& events) {
    if (!index_ || events.empty()) {
        return;
    }
    auto opening = index_->opening(events);
    if (opening.missing != 0) {
        session_.log(wwiser::LogLevel::Warning, tx(Text::EventSearchMissing).arg(opening.missing));
    }
    if (opening.inputs.empty()) {
        return;
    }
    std::set<QString> names;
    for (const auto& input : opening.inputs) {
        names.insert(qs(input.file.filename()));
    }
    session_.log(wwiser::LogLevel::Info,
                 tx(Text::EventSearchOpening).arg(QStringList(names.begin(), names.end()).join(QStringLiteral(", "))));
    session_.open_found(std::move(opening.inputs), std::move(opening.packed));
}

}  // namespace wq::gui
