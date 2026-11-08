#include "name_bases_dialog.hpp"

#include "name_base_store.hpp"
#include "qt_text.hpp"
#include "session.hpp"
#include "title_bar.hpp"

#include "core/name_bases.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <exception>

namespace wwgui {
namespace {

enum Column { Title, Kind, File, Names, Found, Columns };
constexpr int kKeyRole = Qt::UserRole;

QLabel* note_label(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("muted"));
    label->setWordWrap(true);
    return label;
}

// Copies `source` into `folder`; asks before replacing a base with that name.
bool copy_base(QWidget* parent, const QString& source, const QString& folder) {
    const QString target = QDir(folder).filePath(QFileInfo(source).fileName());
    if (QFileInfo(source).absoluteFilePath() == QFileInfo(target).absoluteFilePath()) {
        return false;
    }
    if (QFile::exists(target)) {
        const auto answer = QMessageBox::question(
            parent, QObject::tr("Базы имён"),
            QObject::tr("База %1 уже есть. Заменить?").arg(QFileInfo(target).fileName()));
        if (answer != QMessageBox::Yes || !QFile::remove(target)) {
            return false;
        }
    }
    return QFile::copy(source, target);
}

}  // namespace

NameBasesDialog::NameBasesDialog(Session& session, QWidget* parent) : QDialog(parent), session_(session) {
    setWindowTitle(tr("Базы имён"));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(720, 420);

    list_ = new QTreeWidget(this);
    list_->setColumnCount(Columns);
    list_->setHeaderLabels({tr("База"), tr("Что внутри"), tr("Файл"), tr("Имён"), tr("Найдено")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(Kind, QHeaderView::Stretch);
    for (const int column : {Title, File, Names, Found}) {
        list_->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }

    auto* add = new QPushButton(tr("Добавить…"), this);
    add->setToolTip(tr("Скопировать файлы .wwnames в папку своих баз"));
    auto* open = new QPushButton(tr("Открыть папку"), this);
    open->setToolTip(QDir::toNativeSeparators(user_bases_folder()));
    auto* reload = new QPushButton(tr("Перечитать"), this);
    reload->setToolTip(tr("Список и содержимое баз ещё раз, если файлы правились"));
    auto* close = new QPushButton(tr("Закрыть"), this);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(open);
    buttons->addStretch();
    buttons->addWidget(reload);
    buttons->addWidget(close);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(12, 10, 12, 12);
    content->setSpacing(10);
    content->addWidget(note_label(tr("Имена для ID, которые Wwise считает из имени: события, переключатели, "
                                     "состояния, параметры, триггеры, шины. Имя из базы берётся, только если "
                                     "у ID нет своего. «Найдено» — сколько имён есть в открытых банках."),
                                  this));
    content->addWidget(list_, 1);
    content->addLayout(buttons);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(installTitleBar(this));
    outer->addLayout(content, 1);

    connect(list_, &QTreeWidget::itemChanged, this, &NameBasesDialog::toggled);
    connect(add, &QPushButton::clicked, this, &NameBasesDialog::add_files);
    connect(open, &QPushButton::clicked, this, [] {
        QDir().mkpath(user_bases_folder());
        QDesktopServices::openUrl(QUrl::fromLocalFile(user_bases_folder()));
    });
    connect(reload, &QPushButton::clicked, this, [this] {
        fill();
        session_.reload_names();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(&session_, &Session::files_changed, this, &NameBasesDialog::fill);
    fill();
}

void NameBasesDialog::fill() {
    const QSignalBlocker blocker(list_);
    list_->clear();
    const auto& ids = session_.hashed_ids();
    for (const auto& entry : list_name_bases()) {
        auto* item = new QTreeWidgetItem(list_);
        item->setData(Title, kKeyRole, entry.key);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Title, base_enabled(entry.key) ? Qt::Checked : Qt::Unchecked);
        item->setText(File, qs(wwiser::path_to_utf8(entry.file.filename())) +
                                (entry.bundled ? tr(" (с программой)") : QString()));
        item->setToolTip(File, QDir::toNativeSeparators(qs(wwiser::path_to_utf8(entry.file))));
        item->setTextAlignment(Names, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(Found, Qt::AlignRight | Qt::AlignVCenter);
        try {
            const auto base = wwtools::read_name_base(entry.file);
            item->setText(Title, qs(base.title));
            if (!base.game.empty()) {
                item->setToolTip(Title, tr("Игра: %1").arg(qs(base.game)));
            }
            item->setText(Kind, qs(base.kind));
            item->setText(Names, QString::number(base.names.size()));
            item->setText(Found, ids.empty() ? tr("—") : QString::number(wwtools::count_found(base, ids)));
            if (!base.rejected_lines.empty()) {
                item->setToolTip(Names, tr("Не имена Wwise: %1 строк, первая — %2")
                                            .arg(base.rejected_lines.size())
                                            .arg(base.rejected_lines.front()));
            }
        } catch (const std::exception& e) {
            item->setText(Title, qs(wwiser::path_to_utf8(entry.file.stem())));
            item->setText(Names, tr("ошибка"));
            item->setToolTip(Names, qs(e.what()));
        }
    }
    if (list_->topLevelItemCount() == 0) {
        auto* item = new QTreeWidgetItem(list_);
        item->setText(Title, tr("Баз нет: добавьте файлы .wwnames"));
        item->setFlags(Qt::NoItemFlags);
    }
}

void NameBasesDialog::toggled(QTreeWidgetItem* item, int column) {
    const QString key = item->data(Title, kKeyRole).toString();
    if (column != Title || key.isEmpty()) {
        return;
    }
    set_base_enabled(key, item->checkState(Title) == Qt::Checked);
    session_.reload_names();
}

void NameBasesDialog::add_files() {
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Добавить базы имён"), last_folder(QStringLiteral("names")),
                                                            tr("Базы имён (*.wwnames)"));
    if (files.isEmpty()) {
        return;
    }
    remember_folder(QStringLiteral("names"), files.front());
    const QString folder = user_bases_folder();
    if (!QDir().mkpath(folder)) {
        QMessageBox::warning(this, tr("Базы имён"), tr("Не удалось создать папку %1").arg(QDir::toNativeSeparators(folder)));
        return;
    }
    QStringList failed;
    for (const QString& file : files) {
        if (!copy_base(this, file, folder) && !QFile::exists(QDir(folder).filePath(QFileInfo(file).fileName()))) {
            failed << QFileInfo(file).fileName();
        }
    }
    if (!failed.isEmpty()) {
        session_.log(wwiser::LogLevel::Error, tr("Не скопированы базы имён: %1").arg(failed.join(QStringLiteral(", "))));
    }
    fill();
}

}  // namespace wwgui
