#include "extract_dialog.h"

#include "encode_settings.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "title_bar.h"

#include <QCheckBox>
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

namespace wq::gui {
namespace {

const QString kFolderKind = QStringLiteral("extract");
const QString kNamingKey = QStringLiteral("extract/names");
const QString kSourceSubfoldersKey = QStringLiteral("extract/sourceSubfolders");

QWidget* folder_row(QDialog* dialog, QLineEdit* edit) {
    auto* row = new QWidget(dialog);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* browse = localized(new QPushButton(row), Text::CommonBrowse);
    layout->addWidget(edit, 1);
    layout->addWidget(browse);
    QObject::connect(browse, &QPushButton::clicked, dialog, [dialog, edit] {
        const QString folder =
            QFileDialog::getExistingDirectory(dialog, tx(Text::ExtractFolderForTheSounds), edit->text());
        if (!folder.isEmpty()) {
            edit->setText(QDir::toNativeSeparators(folder));
        }
    });
    return row;
}

QComboBox* naming_combo(QWidget* parent) {
    auto* combo = new QComboBox(parent);
    combo->addItem(tx(Text::ExtractByID123456Wav), static_cast<int>(wq::audio::MediaNaming::Id));
    combo->addItem(tx(Text::ExtractReadableSoundOrEventName123456), static_cast<int>(wq::audio::MediaNaming::Readable));
    localized(combo, Text::ExtractTheNameOfTheSoundOr, &QWidget::setToolTip);
    const int saved = settings().value(kNamingKey, static_cast<int>(wq::audio::MediaNaming::Readable)).toInt();
    combo->setCurrentIndex(std::max(0, combo->findData(saved)));
    return combo;
}

}  // namespace

std::optional<wq::audio::MediaExportOptions> ask_extract_options(QWidget* parent, const QString& title,
                                                                 std::size_t count) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);

    auto* folder = new QLineEdit(QDir::toNativeSeparators(last_folder(kFolderKind)), &dialog);
    auto* encoding = new EncodeSettingsWidget(true, QStringLiteral("extract"), &dialog);
    auto* naming = naming_combo(&dialog);
    auto* source_subfolders = localized(new QCheckBox(&dialog), Text::ExtractSourceSubfolders);
    localized(source_subfolders, Text::ExtractSourceSubfoldersTip, &QWidget::setToolTip);
    source_subfolders->setChecked(settings().value(kSourceSubfoldersKey, false).toBool());

    auto* where = new QLabel(tx(Text::ExtractWhereToSounds).arg(count), &dialog);
    where->setObjectName(QStringLiteral("sectionTitle"));
    auto* note = localized(new QLabel(&dialog), Text::ExtractTheSoundsOfABankGo);
    note->setObjectName(QStringLiteral("muted"));
    note->setWordWrap(true);
    auto* how = localized(new QLabel(&dialog), Text::ExtractFormatAndNames);
    how->setObjectName(QStringLiteral("sectionTitle"));
    auto* names_form = new QFormLayout;
    names_form->setContentsMargins(0, 0, 0, 0);
    add_localized_row(*names_form, Text::ExtractFileNames, naming);
    names_form->addRow(QString(), source_subfolders);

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
    install_title_bar(&dialog, *outer);
    outer->addLayout(content);
    dialog.resize(560, dialog.sizeHint().height());
    remember_geometry(&dialog, QStringLiteral("extract"));

    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    const QString chosen = folder->text().trimmed();
    remember_folder(kFolderKind, chosen);
    settings().setValue(kNamingKey, naming->currentData());
    settings().setValue(kSourceSubfoldersKey, source_subfolders->isChecked());
    encoding->save();

    wq::audio::MediaExportOptions options;
    options.folder = to_path(chosen);
    options.encode = encoding->settings();
    options.naming = static_cast<wq::audio::MediaNaming>(naming->currentData().toInt());
    options.source_subfolders = source_subfolders->isChecked();
    return options;
}

}  // namespace wq::gui
