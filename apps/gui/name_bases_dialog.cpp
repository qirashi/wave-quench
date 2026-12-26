#include "name_bases_dialog.h"

#include "busy_bar.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "name_base_store.h"
#include "name_base_updater.h"
#include "qt_text.h"
#include "session.h"
#include "title_bar.h"

#include "core/name_bases.h"
#include "i18n/language.h"

#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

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
        session_.reload_names();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(&session_, &Session::files_changed, this, &NameBasesDialog::fill);
    fill();
}

void NameBasesDialog::fill() {
    list_->clear();
    const auto& ids = session_.hashed_ids();
    std::optional<bool> bundled;
    bool alternate = false;
    for (const auto& entry : list_name_bases()) {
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
        try {
            const auto base = wq::read_name_base(entry.file);
            const std::string_view language = i18n::code(ui_language());
            name = qs(base.name.in(language));
            description = qs(base.title.in(language));
            count = QStringLiteral("%1 / %2")
                        .arg(ids.empty() ? QStringLiteral("—") : QString::number(wq::count_found(base, ids)))
                        .arg(base.names.size());
            details = skipped_lines(base);
        } catch (const std::exception& e) {
            count = tx(Text::NameBasesError);
            details = qs(e.what());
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
    fill();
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
    updater_->start();
}

void NameBasesDialog::finish_update(const NameBaseUpdateResult& result) {
    busy_bar_->hide();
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
