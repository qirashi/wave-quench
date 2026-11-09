#include "add_sounds_dialog.h"

#include "blocks.h"
#include "media_actions.h"
#include "object_kinds.h"
#include "qt_text.h"
#include "title_bar.h"

#include "core/node_text.h"
#include "core/variants.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace wwgui {
namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("AddSoundsDialog", text);
}

QString kind_hint(wwtools::ContainerKind kind) {
    switch (kind) {
        case wwtools::ContainerKind::Random:
            return tr("Каждый файл станет вариантом: контейнер играет один из них — случайно или по очереди, "
                      "как настроен.");
        case wwtools::ContainerKind::Switch:
            return tr("Звуки одного переключателя играют вместе. Чтобы переключатель играл случайный из "
                      "нескольких, добавьте их в его Random-контейнер.");
        case wwtools::ContainerKind::Blend:
            return tr("Все звуки Blend-контейнера играют одновременно, слоем к остальным.");
    }
    return {};
}

QString storage_hint(wwtools::VariantStorage storage) {
    switch (storage) {
        case wwtools::VariantStorage::Bank:
            return tr("Звук загружается с банком и занимает память всё время, пока банк загружен.");
        case wwtools::VariantStorage::Prefetch:
            return tr("Так хранит большинство звуков игра: начало играет сразу из банка, остальное читается из "
                      "пакета.");
        case wwtools::VariantStorage::Streamed:
            return tr("Звук читается из пакета при каждом запуске; первый раз может начаться с задержкой.");
    }
    return {};
}

class AddSoundsDialog : public QDialog {
public:
    AddSoundsDialog(QWidget* parent, const wwtools::Workspace& workspace, const wwiser::Object& container,
                    const wwiser::Object& like, const QStringList& files)
        : QDialog(parent), kind_(*wwtools::container_kind(container)) {
        setWindowTitle(tr("Добавить звуки"));

        auto* title = new QLabel(tr("%1 · %2").arg(object_title(container), object_kind_text(container)), this);
        title->setObjectName(QStringLiteral("sectionTitle"));
        auto* hint = muted(kind_hint(kind_));
        auto* copy = muted(tr("Новый звук — копия «%1» с её громкостью, шиной и прочими настройками; файл кодируется "
                              "так же, как её .wem.")
                               .arg(object_title(like)));

        list_ = new QListWidget(this);
        list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
        for (const QString& file : files) {
            add_file(file);
        }
        auto* add = new QPushButton(tr("Добавить файлы…"), this);
        auto* remove = new QPushButton(tr("Убрать"), this);
        connect(add, &QPushButton::clicked, this, [this] {
            for (const QString& file : media_actions::choose_sounds(this, tr("Звуки для контейнера"))) {
                add_file(file);
            }
            update_ok();
        });
        connect(remove, &QPushButton::clicked, this, [this] {
            qDeleteAll(list_->selectedItems());
            update_ok();
        });
        auto* file_buttons = new QHBoxLayout;
        file_buttons->addWidget(add);
        file_buttons->addWidget(remove);
        file_buttons->addStretch(1);

        auto* form = new QFormLayout;
        if (kind_ == wwtools::ContainerKind::Switch) {
            form->addRow(tr("Переключатель"), make_switches(container));
        }
        form->addRow(tr("Где хранить .wem"), make_storage(workspace, like));
        storage_hint_ = muted({});
        update_storage_hint();

        buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons_->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("primaryButton"));
        buttons_->button(QDialogButtonBox::Cancel)->setText(tr("Отмена"));
        connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
        update_ok();

        auto* content = new QVBoxLayout;
        content->setContentsMargins(12, 10, 12, 12);
        content->setSpacing(10);
        content->addWidget(title);
        content->addWidget(hint);
        content->addWidget(list_block(list_, this), 1);
        content->addLayout(file_buttons);
        content->addLayout(form);
        content->addWidget(storage_hint_);
        content->addWidget(copy);
        content->addWidget(buttons_);
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);
        outer->addWidget(installTitleBar(this));
        outer->addLayout(content, 1);
        resize(640, 520);
    }

    NewSounds choice() const {
        NewSounds result;
        for (int i = 0; i < list_->count(); ++i) {
            result.files << list_->item(i)->data(Qt::UserRole).toString();
        }
        if (switches_ && switches_->currentData().isValid()) {
            result.options.switch_id = switches_->currentData().toLongLong();
        }
        result.options.storage = static_cast<wwtools::VariantStorage>(storage_->currentData().toInt());
        if (result.options.storage != wwtools::VariantStorage::Bank) {
            result.options.package = package_;
        }
        return result;
    }

private:
    QLabel* muted(const QString& text) {
        auto* label = new QLabel(text, this);
        label->setObjectName(QStringLiteral("muted"));
        label->setWordWrap(true);
        return label;
    }

    void add_file(const QString& file) {
        for (int i = 0; i < list_->count(); ++i) {
            if (list_->item(i)->data(Qt::UserRole).toString() == file) {
                return;
            }
        }
        auto* item = new QListWidgetItem(QFileInfo(file).fileName(), list_);
        item->setData(Qt::UserRole, file);
        item->setToolTip(QDir::toNativeSeparators(file));
    }

    // The switches with their sounds; the default one first chosen.
    QComboBox* make_switches(const wwiser::Object& container) {
        switches_ = new QComboBox(this);
        const auto* fallback = wwiser::find_field(container, "ulDefaultSwitch");
        const auto default_switch = fallback ? fallback->int_value() : 0;
        for (const auto& group : wwtools::switch_groups(container)) {
            switches_->addItem(tr("%1 · звуков: %2").arg(switch_name(group)).arg(group.nodes.size()),
                               QVariant::fromValue<qlonglong>(group.id));
            if (group.id == default_switch) {
                switches_->setCurrentIndex(switches_->count() - 1);
            }
        }
        switches_->addItem(tr("Ни один (звук не прозвучит, пока его не назначат)"));
        return switches_;
    }

    // As the copied sound keeps its .wem, if a package for it is open.
    QComboBox* make_storage(const wwtools::Workspace& workspace, const wwiser::Object& like) {
        storage_ = new QComboBox(this);
        package_ = workspace.stream_package(like);
        const QString package =
            package_ ? qs(workspace.packages()[*package_].input.file.filename()) : tr("пакет не открыт");
        storage_->addItem(tr("В банке целиком"), static_cast<int>(wwtools::VariantStorage::Bank));
        storage_->addItem(tr("Начало в банке, весь файл — в %1").arg(package),
                          static_cast<int>(wwtools::VariantStorage::Prefetch));
        storage_->addItem(tr("Только в %1 (потоком)").arg(package), static_cast<int>(wwtools::VariantStorage::Streamed));
        const auto like_storage = wwtools::storage_of(like);
        if (package_ && like_storage != wwtools::VariantStorage::Bank) {
            storage_->setCurrentIndex(storage_->findData(static_cast<int>(like_storage)));
        }
        if (!package_) {
            for (const int row : {1, 2}) {
                storage_->setItemData(row, false, Qt::UserRole - 1);  // disabled
            }
            storage_->setToolTip(tr("Откройте .pck банка, чтобы класть звуки в него"));
        }
        connect(storage_, &QComboBox::currentIndexChanged, this, [this] { update_storage_hint(); });
        return storage_;
    }

    void update_storage_hint() {
        if (storage_hint_) {
            storage_hint_->setText(storage_hint(static_cast<wwtools::VariantStorage>(storage_->currentData().toInt())));
        }
    }

    void update_ok() {
        auto* ok = buttons_ ? buttons_->button(QDialogButtonBox::Ok) : nullptr;
        if (ok) {
            ok->setText(tr("Добавить (%1)").arg(list_->count()));
            ok->setEnabled(list_->count() > 0);
        }
    }

    wwtools::ContainerKind kind_;
    QListWidget* list_ = nullptr;
    QComboBox* switches_ = nullptr;
    QComboBox* storage_ = nullptr;
    QLabel* storage_hint_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
    std::optional<std::size_t> package_;
};

}  // namespace

QString switch_name(const wwtools::SwitchGroup& group) {
    const auto name = group.field ? wwtools::id_name(*group.field) : std::string{};
    return name.empty() ? id_text(group.id) : qs(name);
}

std::optional<NewSounds> choose_new_sounds(QWidget* parent, const wwtools::Workspace& workspace,
                                           const wwiser::Object& container, const wwiser::Object& like,
                                           const QStringList& files) {
    AddSoundsDialog dialog(parent, workspace, container, like, files);
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    return dialog.choice();
}

}  // namespace wwgui
