#include "name_bases_dialog.h"

#include "busy_bar.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "name_base_store.h"
#include "name_base_updater.h"
#include "qt_text.h"
#include "session.h"
#include "title_bar.h"

#include "core/media_names.h"
#include "core/name_bases.h"
#include "i18n/language.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>
#include <optional>
#include <string_view>

namespace wq::gui {
namespace {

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
        const auto answer =
            QMessageBox::question(parent, tx(Text::NameBasesNameBases),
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
    if (!base.unknown_section_lines.empty()) {
        lines << tx(Text::NameBasesUnknownSections)
                     .arg(base.unknown_section_lines.size())
                     .arg(base.unknown_section_lines.front());
    }
    return lines.join(QLatin1Char('\n'));
}

}  // namespace

NameBasesDialog::NameBasesDialog(Session& session, QWidget* parent) : QDialog(parent), session_(session) {
    setWindowTitle(tx(Text::NameBasesNameBases));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(760, 560);

    list_ = new QListWidget(this);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setSpacing(1);

    auto* add = localized(new QPushButton(this), Text::NameBasesAdd);
    localized(add, Text::NameBasesCopyWqnFilesToTheFolder, &QWidget::setToolTip);
    import_button_ = localized(new QPushButton(this), Text::NameBasesImportMedia);
    localized(import_button_, Text::NameBasesImportMediaHint, &QWidget::setToolTip);
    connect(import_button_, &QPushButton::clicked, this, &NameBasesDialog::import_media);
    auto* open = localized(new QPushButton(this), Text::CommonOpenFolder);
    open->setToolTip(QDir::toNativeSeparators(user_bases_folder()));
    updater_ = new NameBaseUpdater(this);
    update_button_ = new QPushButton(this);
    localized(update_button_, Text::NameBasesUpdateHint, &QWidget::setToolTip);
    bind_ui_text(update_button_, [this] {
        update_button_->setText(tx(updater_->running() ? Text::CommonCancel : Text::NameBasesUpdate));
    });
    auto* apply = localized(new QPushButton(this), Text::FieldsApply);
    localized(apply, Text::NameBasesApplyHint, &QWidget::setToolTip);
    auto* close = localized(new QPushButton(this), Text::CommonClose);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(import_button_);
    buttons->addWidget(open);
    buttons->addWidget(update_button_);
    buttons->addStretch();
    buttons->addWidget(apply);
    buttons->addWidget(close);

    status_row_ = new QWidget(this);
    auto* status_layout = new QHBoxLayout(status_row_);
    status_layout->setContentsMargins(0, 0, 0, 0);
    status_layout->setSpacing(8);
    busy_bar_ = new BusyBar(status_row_);
    busy_bar_->hide();
    status_label_ = note_label({}, status_row_);
    status_label_->setWordWrap(true);
    status_layout->addWidget(busy_bar_);
    status_layout->addWidget(status_label_, 1);
    status_row_->hide();

    auto* content = new QVBoxLayout;
    content->setContentsMargins(12, 10, 12, 12);
    content->setSpacing(10);
    content->addWidget(note_label(tx(Text::NameBasesNamesForHashedIds), this));
    content->addWidget(list_, 1);
    content->addWidget(status_row_);
    content->addLayout(buttons);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    install_title_bar(this, *outer);
    outer->addLayout(content, 1);
    remember_geometry(this, QStringLiteral("name-bases"));

    connect(add, &QPushButton::clicked, this, &NameBasesDialog::add_files);
    connect(open, &QPushButton::clicked, this, [] {
        QDir().mkpath(user_bases_folder());
        QDesktopServices::openUrl(QUrl::fromLocalFile(user_bases_folder()));
    });
    connect(update_button_, &QPushButton::clicked, this, &NameBasesDialog::toggle_update);
    connect(updater_, &NameBaseUpdater::progress, this, [this](const QString& message) {
        status_label_->setText(message);
    });
    connect(updater_, &NameBaseUpdater::finished, this, &NameBasesDialog::finish_update);
    connect(apply, &QPushButton::clicked, this, [this] {
        for (auto it = pending_.cbegin(); it != pending_.cend(); ++it) {
            set_base_enabled(it.key(), it.value());
        }
        pending_.clear();
        fill();
        emit bases_changed();
        session_.reload_names();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(&session_, &Session::files_changed, this, &NameBasesDialog::fill);
    fill();
}

struct NameBasesDialog::Listing {
    struct Row {
        NameBaseEntry entry;
        std::filesystem::file_time_type modified{};
        std::uintmax_t bytes{};
        std::shared_ptr<const NameBase> base;
        QString error;
        QString count;
    };
    std::vector<Row> rows;
};

void NameBasesDialog::refresh() {
    fill();
}

void NameBasesDialog::fill() {
    if (!listing_ && list_->count() == 0) {
        auto* loading = new QListWidgetItem(tx(Text::NameBasesLoading), list_);
        loading->setFlags(Qt::NoItemFlags);
    }
    using Result = std::shared_ptr<Listing>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, generation = ++generation_] {
        watcher->deleteLater();
        if (generation == generation_) {
            listing_ = watcher->result();
            show_listing();
        }
    });
    watcher->setFuture(
        QtConcurrent::run([previous = listing_, ids = session_.hashed_ids(), media = session_.workspace().media_ids(),
                           bundled = to_path(bundled_bases_folder()), updated = to_path(updated_bases_folder()),
                           user = to_path(user_bases_folder())] {
            auto result = std::make_shared<Listing>();
            for (const auto& entry : list_name_bases(bundled, updated, user)) {
                auto& row = result->rows.emplace_back();
                row.entry = entry;
                try {
                    row.modified = std::filesystem::last_write_time(entry.file);
                    row.bytes = std::filesystem::file_size(entry.file);
                    if (previous) {
                        const auto old = std::ranges::find_if(previous->rows, [&](const Listing::Row& item) {
                            return item.entry.file == entry.file && item.modified == row.modified &&
                                   item.bytes == row.bytes;
                        });
                        if (old != previous->rows.end()) {
                            row.base = old->base;
                        }
                    }
                    if (!row.base) {
                        row.base = std::make_shared<NameBase>(read_name_base(entry.file));
                    }
                    const auto found = ids.empty() && media.empty()
                                           ? QStringLiteral("—")
                                           : QString::number(count_found(*row.base, ids, media));
                    row.count = QStringLiteral("%1 / %2").arg(found).arg(row.base->size());
                } catch (const std::exception& e) {
                    row.error = qs(e.what());
                }
            }
            return result;
        }));
}

void NameBasesDialog::show_listing() {
    list_->clear();
    std::optional<bool> bundled;
    bool alternate = false;
    for (const auto& item_data : listing_->rows) {
        const auto& entry = item_data.entry;
        if (bundled != entry.bundled) {
            bundled = entry.bundled;
            auto* section = new QListWidgetItem(tx(entry.bundled ? Text::NameBasesBundled : Text::NameBasesUser), list_);
            section->setFlags(Qt::NoItemFlags);
            alternate = false;
        }
        QString name = qs(entry.file.stem());
        QString description;
        QString count;
        QString details;
        if (item_data.base) {
            const auto& base = *item_data.base;
            const std::string_view language = i18n::code(ui_language());
            name = qs(base.name.in(language));
            description = qs(base.title.in(language));
            count = item_data.count;
            details = skipped_lines(base);
        } else {
            count = tx(Text::NameBasesError);
            details = item_data.error;
        }
        auto* row = new QWidget(list_);
        row->setObjectName(QStringLiteral("nameBaseRow"));
        row->setAttribute(Qt::WA_StyledBackground);
        row->setStyleSheet(QStringLiteral("#nameBaseRow { background: %1; border-radius: 3px; }")
                               .arg(list_->palette().color(alternate ? QPalette::Base : QPalette::AlternateBase).name()));
        alternate = !alternate;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(8, 2, 8, 2);
        auto* check = new QCheckBox(row);
        check->setChecked(pending_.value(entry.key, base_enabled(entry.key)));
        check->setAccessibleName(name);
        layout->addWidget(check);
        auto* labels = new QVBoxLayout;
        labels->setSpacing(0);
        auto* title = new QLabel(row);
        title->setTextFormat(Qt::RichText);
        QString file_label = qs(entry.file.filename()).toHtmlEscaped();
        if (entry.updated) {
            file_label += QStringLiteral(" · %1").arg(tx(Text::NameBasesUpdatedTag).toHtmlEscaped());
        }
        title->setText(QStringLiteral("<b>%1</b> (%2)").arg(name.toHtmlEscaped(), file_label));
        labels->addWidget(title);
        if (!description.isEmpty()) {
            auto* note = note_label(description, row);
            note->setTextFormat(Qt::PlainText);
            note->setWordWrap(false);
            labels->addWidget(note);
        }
        layout->addLayout(labels, 1);
        auto* found = new QLabel(count, row);
        found->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        found->setToolTip(tx(Text::NameBasesFound) + QStringLiteral(" / ") + tx(Text::NameBasesNames));
        layout->addWidget(found);
        row->setToolTip(QDir::toNativeSeparators(qs(entry.file)) +
                        (details.isEmpty() ? QString() : QStringLiteral("\n") + details));
        auto* item = new QListWidgetItem(list_);
        item->setSizeHint(row->sizeHint());
        list_->setItemWidget(item, row);
        connect(check, &QCheckBox::toggled, this, [this, key = entry.key](bool enabled) {
            if (enabled == base_enabled(key)) {
                pending_.remove(key);
            } else {
                pending_.insert(key, enabled);
            }
        });
    }
    if (list_->count() == 0) {
        auto* item = new QListWidgetItem(tx(Text::NameBasesNoBasesAddWqnFiles), list_);
        item->setFlags(Qt::NoItemFlags);
    }
}

void NameBasesDialog::import_media() {
    const auto files =
        QFileDialog::getOpenFileNames(this, tx(Text::NameBasesImportMediaTitle), last_folder(QStringLiteral("names")),
                                      tx(Text::NameBasesReportFilter));
    if (files.isEmpty()) {
        return;
    }
    remember_folder(QStringLiteral("names"), files.front());
    auto name =
        QInputDialog::getText(this, tx(Text::NameBasesImportMediaTitle), tx(Text::NameBasesFileName), QLineEdit::Normal,
                              QFileInfo(files.front()).completeBaseName() + QStringLiteral("_media.wqn"))
            .trimmed();
    if (name.isEmpty()) {
        return;
    }
    if (!name.endsWith(QStringLiteral(".wqn"), Qt::CaseInsensitive)) {
        name += QStringLiteral(".wqn");
    }
    const auto output = to_path(QDir(user_bases_folder()).filePath(name));
    if (name != QFileInfo(name).fileName() || name.size() <= 4 ||
        !wq::valid_file_component(name.chopped(4).toStdString()) || !wq::valid_file_component(name.toStdString()) ||
        QFileInfo::exists(qs(output))) {
        QMessageBox::warning(this, tx(Text::NameBasesImportMediaTitle), tx(Text::NameBasesNewFileRequired));
        return;
    }
    std::vector<std::filesystem::path> reports;
    for (const auto& file : files) {
        reports.push_back(to_path(file));
    }
    using Result = std::pair<MediaImportResult, QString>;
    auto* watcher = new QFutureWatcher<Result>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, name] {
        watcher->deleteLater();
        const auto [imported, error] = watcher->result();
        busy_bar_->hide();
        import_button_->setEnabled(true);
        update_button_->setEnabled(true);
        if (!error.isEmpty()) {
            status_label_->setText(tx(Text::NameBasesImportFailed).arg(error));
            return;
        }
        pending_.insert(QStringLiteral("user/") + name, true);
        status_label_->setText(imported.skipped_conflicts > 0
                                   ? tx(Text::NameBasesImportedWithConflicts)
                                         .arg(imported.written)
                                         .arg(imported.skipped_conflicts)
                                         .arg(name)
                                   : tx(Text::NameBasesImported).arg(imported.written).arg(name));
        fill();
        emit bases_changed();
    });
    import_button_->setEnabled(false);
    update_button_->setEnabled(false);
    status_label_->setText(tx(Text::NameBasesImporting));
    status_row_->show();
    busy_bar_->show();
    watcher->setFuture(QtConcurrent::run([reports = std::move(reports), output]() -> Result {
        try {
            return {import_media_base(reports, output), {}};
        } catch (const std::exception& e) {
            return {{}, qs(e.what())};
        }
    }));
}

void NameBasesDialog::add_files() {
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tx(Text::NameBasesAddNameBases), last_folder(QStringLiteral("names")), tx(Text::NameBasesNameBasesWqn));
    if (files.isEmpty()) {
        return;
    }
    remember_folder(QStringLiteral("names"), files.front());
    const QString folder = user_bases_folder();
    if (!QDir().mkpath(folder)) {
        QMessageBox::warning(this, tx(Text::NameBasesNameBases),
                             tx(Text::NameBasesCouldntCreateFolder).arg(QDir::toNativeSeparators(folder)));
        return;
    }
    QStringList failed;
    for (const QString& file : files) {
        if (!copy_base(this, file, folder) && !QFile::exists(QDir(folder).filePath(QFileInfo(file).fileName()))) {
            failed << QFileInfo(file).fileName();
        }
    }
    if (!failed.isEmpty()) {
        session_.log(wwiser::LogLevel::Error,
                     tx(Text::NameBasesNameBasesNotCopied).arg(failed.join(QStringLiteral(", "))));
    }
    listing_.reset();  // A copied file can preserve the previous size and timestamp.
    fill();
    emit bases_changed();
}

void NameBasesDialog::toggle_update() {
    if (updater_->running()) {
        updater_->cancel();
        return;
    }
    status_label_->setText(tx(Text::NameBasesCheckingUpdates));
    busy_bar_->show();
    status_row_->show();
    update_button_->setText(tx(Text::CommonCancel));
    import_button_->setEnabled(false);
    updater_->start();
}

void NameBasesDialog::finish_update(const NameBaseUpdateResult& result) {
    busy_bar_->hide();
    import_button_->setEnabled(true);
    update_button_->setText(tx(Text::NameBasesUpdate));

    if (result.cancelled) {
        status_label_->setText(tx(Text::NameBasesUpdateCancelled));
        status_row_->show();
        return;
    }
    if (!result.ok) {
        const QString message = tx(Text::NameBasesUpdateError).arg(result.error);
        status_label_->setText(message);
        status_row_->show();
        session_.log(wwiser::LogLevel::Error, message);
        return;
    }

    QStringList parts;
    if (!result.updated.isEmpty()) {
        parts << tx(Text::NameBasesUpdatedSummary).arg(result.updated.join(QStringLiteral(", ")));
    }
    if (!result.added.isEmpty()) {
        parts << tx(Text::NameBasesAddedSummary).arg(result.added.join(QStringLiteral(", ")));
    }
    if (!result.removed.isEmpty()) {
        parts << tx(Text::NameBasesRemovedSummary).arg(result.removed.join(QStringLiteral(", ")));
    }
    if (!result.skipped_newer.isEmpty()) {
        parts << tx(Text::NameBasesSkippedNewerVersion).arg(result.skipped_newer.join(QStringLiteral(", ")));
    }
    if (!result.failed_files.isEmpty()) {
        parts << tx(Text::NameBasesFailedDownload).arg(result.failed_files.join(QStringLiteral(", ")));
    }
    const QString message = parts.isEmpty() ? tx(Text::NameBasesUpToDate) : parts.join(QStringLiteral(" · "));
    status_label_->setText(message);
    status_row_->show();

    if (!result.skipped_newer.isEmpty() || !result.failed_files.isEmpty()) {
        session_.log(wwiser::LogLevel::Warning, message);
    } else if (!parts.isEmpty()) {
        session_.log(wwiser::LogLevel::Info, message);
    }

    fill();
    if (!result.updated.isEmpty() || !result.added.isEmpty() || !result.removed.isEmpty()) {
        emit bases_changed();
    }

    const auto is_enabled_official = [](const QStringList& names) {
        for (const QString& name : names) {
            if (base_enabled(QStringLiteral("app/") + name)) {
                return true;
            }
        }
        return false;
    };
    if (is_enabled_official(result.updated) || is_enabled_official(result.removed)) {
        session_.reload_names();
    }
}

}  // namespace wq::gui
