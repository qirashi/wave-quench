#include "extract_dialog.h"

#include "encode_settings.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "title_bar.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace wwgui {
namespace {

const QString kFolderKind = QStringLiteral("extract");
const QString kNamingKey = QStringLiteral("extract/names");

QWidget* folder_row(QDialog* dialog, QLineEdit* edit) {
    auto* row = new QWidget(dialog);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* browse = new QPushButton(tx(Text::CommonBrowse), row);
    layout->addWidget(edit, 1);
    layout->addWidget(browse);
    QObject::connect(browse, &QPushButton::clicked, dialog, [dialog, edit] {
        const QString folder = QFileDialog::getExistingDirectory(dialog, tx(Text::ExtractFolderForTheSounds), edit->text());
        if (!folder.isEmpty()) {
            edit->setText(QDir::toNativeSeparators(folder));
        }
    });
    return row;
}

QComboBox* naming_combo(QWidget* parent) {
    auto* combo = new QComboBox(parent);
    combo->addItem(tx(Text::ExtractByID123456Wav), static_cast<int>(wwtools::audio::MediaNaming::Id));
    combo->addItem(tx(Text::ExtractReadableSoundOrEventName123456),
                   static_cast<int>(wwtools::audio::MediaNaming::Readable));
    combo->setToolTip(tx(Text::ExtractTheNameOfTheSoundOr));
    const int saved = settings().value(kNamingKey, static_cast<int>(wwtools::audio::MediaNaming::Readable)).toInt();
    combo->setCurrentIndex(std::max(0, combo->findData(saved)));
    return combo;
}

}  // namespace

std::optional<wwtools::audio::MediaExportOptions> ask_extract_options(QWidget* parent, const QString& title,
                                                                      std::size_t count) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);

    auto* folder = new QLineEdit(QDir::toNativeSeparators(last_folder(kFolderKind)), &dialog);
    auto* encoding = new EncodeSettingsWidget(true, QStringLiteral("extract"), &dialog);
    auto* naming = naming_combo(&dialog);

    auto* where = new QLabel(tx(Text::ExtractWhereToSounds).arg(count), &dialog);
    where->setObjectName(QStringLiteral("sectionTitle"));
    auto* note = new QLabel(tx(Text::ExtractTheSoundsOfABankGo), &dialog);
    note->setObjectName(QStringLiteral("muted"));
    note->setWordWrap(true);
    auto* how = new QLabel(tx(Text::ExtractFormatAndNames), &dialog);
    how->setObjectName(QStringLiteral("sectionTitle"));
    auto* names_form = new QFormLayout;
    names_form->setContentsMargins(0, 0, 0, 0);
    names_form->addRow(tx(Text::ExtractFileNames), naming);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tx(Text::ExtractExtract));
    buttons->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("primaryButton"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tx(Text::CommonCancel));
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&dialog, folder] {
        if (!folder->text().trimmed().isEmpty()) {
            dialog.accept();
        }
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(12, 10, 12, 12);
    content->setSpacing(10);
    content->addWidget(where);
    content->addWidget(folder_row(&dialog, folder));
    content->addWidget(note);
    content->addWidget(how);
    content->addWidget(encoding);
    content->addLayout(names_form);
    content->addSpacing(6);
    content->addWidget(buttons);
    auto* outer = new QVBoxLayout(&dialog);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addWidget(installTitleBar(&dialog));
    outer->addLayout(content);
    dialog.resize(560, dialog.sizeHint().height());
    remember_geometry(&dialog, QStringLiteral("extract"));

    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    const QString chosen = folder->text().trimmed();
    remember_folder(kFolderKind, chosen);
    settings().setValue(kNamingKey, naming->currentData());
    encoding->save();

    wwtools::audio::MediaExportOptions options;
    options.folder = to_path(chosen);
    options.encode = encoding->settings();
    options.naming = static_cast<wwtools::audio::MediaNaming>(naming->currentData().toInt());
    return options;
}

}  // namespace wwgui
