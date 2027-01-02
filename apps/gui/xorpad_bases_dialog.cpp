#include "xorpad_bases_dialog.h"

#include "busy_bar.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "session.h"
#include "title_bar.h"
#include "xorpad_store.h"
#include "xorpad_updater.h"

#include "icons/icons.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QSaveFile>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>

namespace wq::gui {
namespace {

constexpr int kSearchNameRole = Qt::UserRole;
constexpr int kIsSectionRole = Qt::UserRole + 1;
constexpr qsizetype kHexPreviewFullLimit = 32;
constexpr qsizetype kHexPreviewTruncated = 24;
constexpr int kHexWordBytes = 4;

QLabel* note_label(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("muted"));
    label->setWordWrap(true);
    return label;
}

QString format_hex_preview(const QByteArray& bytes) {
    const bool truncated = bytes.size() > kHexPreviewFullLimit;
    const qsizetype count = truncated ? kHexPreviewTruncated : bytes.size();
    QStringList groups;
    for (qsizetype i = 0; i < count; i += kHexWordBytes) {
        const qsizetype len = std::min<qsizetype>(kHexWordBytes, count - i);
        groups.append(QString::fromLatin1(bytes.mid(i, len).toHex()));
    }
    QString text = groups.join(QLatin1Char(' '));
    if (truncated) {
        text += QStringLiteral("…");
    }
    return text;
}

bool read_key_bytes(const std::filesystem::path& file, QByteArray& out, QString& error) {
    QFile in(qs(file));
    if (!in.open(QIODevice::ReadOnly)) {
        error = in.errorString();
        return false;
    }
    out = in.readAll();
    if (in.error() != QFile::NoError) {
        error = in.errorString();
        return false;
    }
    return true;
}

QString suggested_xorpad_name(const QString& source) {
    const QFileInfo info(source);
    if (info.fileName().compare(QStringLiteral("xorpad.bin"), Qt::CaseInsensitive) == 0) {
        return info.dir().dirName().trimmed();
    }
    return info.completeBaseName().trimmed();
}

}  // namespace

XorpadBasesDialog::XorpadBasesDialog(Session& session, QWidget* parent) : QDialog(parent), session_(session) {
    setWindowTitle(tx(Text::XorpadBasesTitle));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(760, 560);

    filter_ = new QLineEdit(this);
    filter_->setClearButtonEnabled(true);
    localized(filter_, Text::XorpadFilterLibrary, &QLineEdit::setPlaceholderText);

    list_ = new QListWidget(this);
    list_->setSelectionMode(QAbstractItemView::NoSelection);
    list_->setSpacing(1);

    auto* add = localized(new QPushButton(this), Text::NameBasesAdd);
    localized(add, Text::XorpadBasesAddHint, &QWidget::setToolTip);
    auto* open = localized(new QPushButton(this), Text::CommonOpenFolder);
    open->setToolTip(QDir::toNativeSeparators(user_xorpads_folder()));
    updater_ = new XorpadUpdater(this);
    update_button_ = new QPushButton(this);
    localized(update_button_, Text::XorpadBasesUpdateHint, &QWidget::setToolTip);
    bind_ui_text(update_button_, [this] {
        update_button_->setText(tx(updater_->running() ? Text::CommonCancel : Text::NameBasesUpdate));
    });
    auto* close = localized(new QPushButton(this), Text::CommonClose);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(add);
    buttons->addWidget(open);
    buttons->addWidget(update_button_);
    buttons->addStretch();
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
    content->addWidget(note_label(tx(Text::XorpadBasesDescription), this));
    content->addWidget(filter_);
    content->addWidget(list_, 1);
    content->addWidget(status_row_);
    content->addLayout(buttons);

    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    install_title_bar(this, *outer);
    outer->addLayout(content, 1);
    remember_geometry(this, QStringLiteral("xorpad-bases"));

    connect(filter_, &QLineEdit::textChanged, this, &XorpadBasesDialog::apply_filter);
    connect(add, &QPushButton::clicked, this, &XorpadBasesDialog::add_file);
    connect(open, &QPushButton::clicked, this, [] {
        QDir().mkpath(user_xorpads_folder());
        QDesktopServices::openUrl(QUrl::fromLocalFile(user_xorpads_folder()));
    });
    connect(update_button_, &QPushButton::clicked, this, &XorpadBasesDialog::toggle_update);
    connect(updater_, &XorpadUpdater::progress, this,
            [this](const QString& message) { status_label_->setText(message); });
    connect(updater_, &XorpadUpdater::finished, this, &XorpadBasesDialog::finish_update);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    fill();
}

void XorpadBasesDialog::fill() {
    list_->clear();
    std::optional<bool> bundled;
    bool alternate = false;
    for (const auto& entry : list_xorpads()) {
        if (bundled != entry.bundled) {
            bundled = entry.bundled;
            auto* section =
                new QListWidgetItem(tx(entry.bundled ? Text::XorpadBasesBundled : Text::XorpadBasesUser), list_);
            section->setFlags(Qt::NoItemFlags);
            section->setData(kIsSectionRole, true);
            alternate = false;
        }

        QByteArray bytes;
        QString read_error;
        QString preview;
        QString size_text;
        if (read_key_bytes(entry.file, bytes, read_error) && !bytes.isEmpty()) {
            preview = format_hex_preview(bytes);
            size_text = tx(Text::XorpadBasesBytes).arg(bytes.size());
        } else {
            size_text = tx(Text::NameBasesError);
        }

        auto* row = new QWidget(list_);
        row->setObjectName(QStringLiteral("xorpadBaseRow"));
        row->setAttribute(Qt::WA_StyledBackground);
        row->setStyleSheet(
            QStringLiteral("#xorpadBaseRow { background: %1; border-radius: 3px; }")
                .arg(list_->palette().color(alternate ? QPalette::Base : QPalette::AlternateBase).name()));
        alternate = !alternate;

        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(8, 4, 8, 4);
        layout->setSpacing(8);

        auto* icon = new QLabel(row);
        icon->setPixmap(icons::get(QStringLiteral("folder")).pixmap(16, 16));
        icon->setFixedSize(16, 16);
        layout->addWidget(icon);

        auto* labels = new QVBoxLayout;
        labels->setSpacing(0);
        auto* title = new QLabel(row);
        title->setTextFormat(Qt::RichText);
        QString title_text = QStringLiteral("<b>%1</b>").arg(entry.name.toHtmlEscaped());
        if (entry.updated) {
            title_text += QStringLiteral(" (%1)").arg(tx(Text::NameBasesUpdatedTag).toHtmlEscaped());
        }
        title->setText(title_text);
        labels->addWidget(title);
        if (!preview.isEmpty()) {
            auto* hex = note_label(preview, row);
            hex->setTextFormat(Qt::PlainText);
            hex->setWordWrap(false);
            labels->addWidget(hex);
        }
        layout->addLayout(labels, 1);

        auto* size = new QLabel(size_text, row);
        size->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        layout->addWidget(size);

        row->setToolTip(QDir::toNativeSeparators(qs(entry.file)) +
                        (read_error.isEmpty() ? QString() : QStringLiteral("\n") + read_error));

        auto* item = new QListWidgetItem(list_);
        item->setData(kSearchNameRole, entry.name);
        item->setData(kIsSectionRole, false);
        item->setSizeHint(row->sizeHint());
        list_->setItemWidget(item, row);
    }

    if (list_->count() == 0) {
        auto* item = new QListWidgetItem(tx(Text::XorpadEmptyLibrary), list_);
        item->setFlags(Qt::NoItemFlags);
        item->setData(kIsSectionRole, true);
    }
    apply_filter();
}

void XorpadBasesDialog::apply_filter() {
    const QString query = filter_->text().trimmed();
    QListWidgetItem* current_section = nullptr;
    bool section_has_visible = false;

    const auto flush_section = [&] {
        if (current_section) {
            current_section->setHidden(!section_has_visible);
        }
    };

    for (int i = 0; i < list_->count(); ++i) {
        QListWidgetItem* item = list_->item(i);
        if (item->data(kIsSectionRole).toBool()) {
            flush_section();
            current_section = item;
            section_has_visible = query.isEmpty();
            continue;
        }
        const QString name = item->data(kSearchNameRole).toString();
        const bool visible = query.isEmpty() || name.contains(query, Qt::CaseInsensitive);
        item->setHidden(!visible);
        if (visible) {
            section_has_visible = true;
        }
    }
    flush_section();
}

void XorpadBasesDialog::add_file() {
    const QString source = QFileDialog::getOpenFileName(
        this, tx(Text::XorpadBasesAddTitle), last_folder(QStringLiteral("xorpads")), tx(Text::SessionXorpadFiles));
    if (source.isEmpty()) {
        return;
    }
    remember_folder(QStringLiteral("xorpads"), source);

    const QFileInfo source_info(source);
    if (source_info.size() <= 0) {
        QMessageBox::warning(this, tx(Text::XorpadBasesTitle),
                             tx(Text::XorpadBasesEmptyFile).arg(source_info.fileName()));
        return;
    }

    bool accepted = false;
    const QString name = QInputDialog::getText(this, tx(Text::XorpadBasesAddTitle), tx(Text::XorpadBasesEnterName),
                                               QLineEdit::Normal, suggested_xorpad_name(source), &accepted)
                             .trimmed();
    if (!accepted) {
        return;
    }
    if (!is_safe_xorpad_name(name)) {
        QMessageBox::warning(this, tx(Text::XorpadBasesTitle), tx(Text::XorpadBasesInvalidName).arg(name));
        return;
    }

    const QString target_dir = QDir(user_xorpads_folder()).filePath(name);
    const QString target = QDir(target_dir).filePath(QStringLiteral("xorpad.bin"));
    if (QFileInfo(source).absoluteFilePath() == QFileInfo(target).absoluteFilePath()) {
        return;
    }
    if (QFile::exists(target)) {
        const auto answer = QMessageBox::question(this, tx(Text::XorpadBasesTitle),
                                                  tx(Text::XorpadBasesAlreadyExistsReplace).arg(name));
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    if (!QDir().mkpath(target_dir)) {
        QMessageBox::warning(this, tx(Text::XorpadBasesTitle),
                             tx(Text::NameBasesCouldntCreateFolder).arg(QDir::toNativeSeparators(target_dir)));
        return;
    }

    QByteArray bytes;
    QString read_error;
    if (!read_key_bytes(to_path(source), bytes, read_error) || bytes.isEmpty()) {
        const QString msg = tx(Text::XorpadBasesNotCopied).arg(name);
        session_.log(wwiser::LogLevel::Error, msg);
        QMessageBox::warning(this, tx(Text::XorpadBasesTitle), msg);
        return;
    }
    QSaveFile out(target);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(bytes) != bytes.size() || !out.commit()) {
        const QString msg = tx(Text::XorpadBasesNotCopied).arg(name);
        session_.log(wwiser::LogLevel::Error, msg);
        QMessageBox::warning(this, tx(Text::XorpadBasesTitle), msg);
        return;
    }
    fill();
}

void XorpadBasesDialog::toggle_update() {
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

void XorpadBasesDialog::finish_update(const XorpadUpdateResult& result) {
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
    if (!result.failed_files.isEmpty()) {
        parts << tx(Text::NameBasesFailedDownload).arg(result.failed_files.join(QStringLiteral(", ")));
    }
    const QString message = parts.isEmpty() ? tx(Text::XorpadBasesUpToDate) : parts.join(QStringLiteral(" · "));
    status_label_->setText(message);
    status_row_->show();

    if (!result.failed_files.isEmpty()) {
        session_.log(wwiser::LogLevel::Warning, message);
    } else if (!parts.isEmpty()) {
        session_.log(wwiser::LogLevel::Info, message);
    }

    fill();
}

}  // namespace wq::gui
