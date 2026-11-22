#include "name_bases_dialog.h"

#include "gui_text.h"
#include "layout_memory.h"
#include "name_base_store.h"
#include "qt_text.h"
#include "session.h"
#include "title_bar.h"

#include "core/name_bases.h"
#include "i18n/language.h"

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
#include <QStringList>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <exception>
#include <string_view>

namespace wq::gui {
namespace {

enum Column { Title, Description, File, Names, Found, Columns };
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
            parent, tx(Text::NameBasesNameBases),
            tx(Text::NameBasesBaseAlreadyExistsReplaceIt).arg(QFileInfo(target).fileName()));
        if (answer != QMessageBox::Yes || !QFile::remove(target)) {
            return false;
        }
    }
    return QFile::copy(source, target);
}

// The lines of the base that were skipped, for a tooltip; empty if none.
QString skipped_lines(const NameBase& base) {
    QStringList lines;
    if (!base.rejected_lines.empty()) {
        lines << tx(Text::NameBasesNotNamesLinesTheFirst)
                     .arg(base.rejected_lines.size())
                     .arg(base.rejected_lines.front());
    }
    if (!base.unknown_tag_lines.empty()) {
        lines << tx(Text::NameBasesUnknownTagsSkipped)
                     .arg(base.unknown_tag_lines.size())
                     .arg(base.unknown_tag_lines.front());
    }
    return lines.join(QLatin1Char('\n'));
}

}  // namespace

NameBasesDialog::NameBasesDialog(Session& session, QWidget* parent) : QDialog(parent), session_(session) {
    setWindowTitle(tx(Text::NameBasesNameBases));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(720, 420);

    list_ = new QTreeWidget(this);
    list_->setColumnCount(Columns);
    list_->setHeaderLabels({tx(Text::NameBasesBase), tx(Text::NameBasesDescription), tx(Text::CommonFile),
                            tx(Text::NameBasesNames), tx(Text::NameBasesFound)});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(Description, QHeaderView::Stretch);
    for (const int column : {Title, File, Names, Found}) {
        list_->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }

    auto* add = new QPushButton(tx(Text::NameBasesAdd), this);
    add->setToolTip(tx(Text::NameBasesCopyWqnFilesToTheFolder));
    auto* open = new QPushButton(tx(Text::CommonOpenFolder), this);
    open->setToolTip(QDir::toNativeSeparators(user_bases_folder()));
    auto* reload = new QPushButton(tx(Text::NameBasesReload), this);
    reload->setToolTip(tx(Text::NameBasesReadTheListAndContentsOf));
    auto* close = new QPushButton(tx(Text::CommonClose), this);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(open);
    buttons->addStretch();
    buttons->addWidget(reload);
    buttons->addWidget(close);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(12, 10, 12, 12);
    content->setSpacing(10);
    content->addWidget(note_label(tx(Text::NameBasesNamesForHashedIds),
                                  this));
    content->addWidget(list_, 1);
    content->addLayout(buttons);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(install_title_bar(this));
    outer->addLayout(content, 1);
    remember_geometry(this, QStringLiteral("name-bases"));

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
                                (entry.bundled ? tx(Text::NameBasesWithTheProgram) : QString()));
        item->setToolTip(File, QDir::toNativeSeparators(qs(wwiser::path_to_utf8(entry.file))));
        item->setTextAlignment(Names, Qt::AlignRight | Qt::AlignVCenter);
        item->setTextAlignment(Found, Qt::AlignRight | Qt::AlignVCenter);
        try {
            const auto base = wq::read_name_base(entry.file);
            const std::string_view language = i18n::code(ui_language());
            item->setText(Title, qs(base.name.in(language)));
            item->setText(Description, qs(base.title.in(language)));
            item->setText(Names, QString::number(base.names.size()));
            item->setText(Found, ids.empty() ? QStringLiteral("—") : QString::number(wq::count_found(base, ids)));
            item->setToolTip(Names, skipped_lines(base));
        } catch (const std::exception& e) {
            item->setText(Title, qs(wwiser::path_to_utf8(entry.file.stem())));
            item->setText(Names, tx(Text::NameBasesError));
            item->setToolTip(Names, qs(e.what()));
        }
    }
    if (list_->topLevelItemCount() == 0) {
        auto* item = new QTreeWidgetItem(list_);
        item->setText(Title, tx(Text::NameBasesNoBasesAddWqnFiles));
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
    const QStringList files = QFileDialog::getOpenFileNames(this, tx(Text::NameBasesAddNameBases), last_folder(QStringLiteral("names")),
                                                            tx(Text::NameBasesNameBasesWqn));
    if (files.isEmpty()) {
        return;
    }
    remember_folder(QStringLiteral("names"), files.front());
    const QString folder = user_bases_folder();
    if (!QDir().mkpath(folder)) {
        QMessageBox::warning(this, tx(Text::NameBasesNameBases), tx(Text::NameBasesCouldntCreateFolder).arg(QDir::toNativeSeparators(folder)));
        return;
    }
    QStringList failed;
    for (const QString& file : files) {
        if (!copy_base(this, file, folder) && !QFile::exists(QDir(folder).filePath(QFileInfo(file).fileName()))) {
            failed << QFileInfo(file).fileName();
        }
    }
    if (!failed.isEmpty()) {
        session_.log(wwiser::LogLevel::Error, tx(Text::NameBasesNameBasesNotCopied).arg(failed.join(QStringLiteral(", "))));
    }
    fill();
}

}  // namespace wq::gui
