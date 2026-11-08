#include "extract_dialog.hpp"

#include "encode_settings.hpp"
#include "qt_text.hpp"
#include "title_bar.hpp"

#include <QComboBox>
#include <QCoreApplication>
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

QString tr(const char* text) {
    return QCoreApplication::translate("ExtractDialog", text);
}

QWidget* folder_row(QDialog* dialog, QLineEdit* edit) {
    auto* row = new QWidget(dialog);
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* browse = new QPushButton(tr("Обзор…"), row);
    layout->addWidget(edit, 1);
    layout->addWidget(browse);
    QObject::connect(browse, &QPushButton::clicked, dialog, [dialog, edit] {
        const QString folder = QFileDialog::getExistingDirectory(dialog, tr("Папка для звуков"), edit->text());
        if (!folder.isEmpty()) {
            edit->setText(QDir::toNativeSeparators(folder));
        }
    });
    return row;
}

QComboBox* naming_combo(QWidget* parent) {
    auto* combo = new QComboBox(parent);
    combo->addItem(tr("По ID: 123456.wav"), static_cast<int>(wwtools::audio::MediaNaming::Id));
    combo->addItem(tr("Понятные: имя звука или события [123456].wav"),
                   static_cast<int>(wwtools::audio::MediaNaming::Readable));
    combo->setToolTip(tr("Имя — у звука или музыкального трека, иначе у первого события, которое его играет. "
                         "ID в скобках остаётся, чтобы файл можно было вернуть на место."));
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

    auto* where = new QLabel(tr("Куда (звуков: %1)").arg(count), &dialog);
    where->setObjectName(QStringLiteral("sectionTitle"));
    auto* note = new QLabel(tr("Звуки банка — в папке с его именем; файлы с тем же именем заменяются."), &dialog);
    note->setObjectName(QStringLiteral("muted"));
    note->setWordWrap(true);
    auto* how = new QLabel(tr("Формат и имена"), &dialog);
    how->setObjectName(QStringLiteral("sectionTitle"));
    auto* names_form = new QFormLayout;
    names_form->setContentsMargins(0, 0, 0, 0);
    names_form->addRow(tr("Имена файлов:"), naming);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Извлечь"));
    buttons->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("primaryButton"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Отмена"));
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
