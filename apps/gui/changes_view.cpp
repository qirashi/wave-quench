#include "changes_view.h"

#include "application.h"
#include "blocks.h"
#include "buttons.h"
#include "icons.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace wwgui {
namespace {

const QString kTargetKey = QStringLiteral("save/inPlace");
const QString kFolderKey = QStringLiteral("save/folder");
const QString kStructureKey = QStringLiteral("save/keepStructure");
const QString kVerifyKey = QStringLiteral("save/verify");

QLabel* section(const QString& text) {
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("sectionTitle"));
    return label;
}

// The HIRC object (or chunk) a field belongs to, for the description.
QString field_owner(const wwiser::Field& field) {
    for (const wwiser::Node* up = field.parent(); up; up = up->parent()) {
        const auto* parent = up->parent();
        if (up->kind() == wwiser::NodeKind::Object &&
            (!parent || parent->kind() == wwiser::NodeKind::Root || parent->name() == "listLoadedItem")) {
            const auto& object = static_cast<const wwiser::Object&>(*up);
            const auto* id = wwtools::id_field(object);
            return id ? QStringLiteral("%1 %2").arg(qs(wwtools::object_kind(object)),
                                                    qs(wwiser::python_str(id->value())))
                      : qs(object.name());
        }
    }
    return {};
}

QString structure_text(const wwtools::Workspace& workspace, const wwtools::Change& change) {
    switch (change.structure) {
        case wwtools::StructureEdit::VariantAdded: {
            QString text = ChangesView::tr("Новый звук %1 в контейнере %2: %3.wem ← %4 (%5)")
                               .arg(change.object)
                               .arg(change.container)
                               .arg(change.media)
                               .arg(qs(change.source.filename()), qs(wwtools::size_text(change.replacement.size())));
            if (change.added_media) {
                text += ChangesView::tr(" · в %1").arg(qs(workspace.location_name(*change.added_media)));
            }
            if (change.switch_id) {
                text += ChangesView::tr(" · переключатель %1").arg(*change.switch_id);
            }
            return text;
        }
        case wwtools::StructureEdit::VariantRemoved: {
            QString text =
                ChangesView::tr("%1 удалён из контейнера %2").arg(change.object).arg(change.container);
            const auto dropped = std::ranges::count_if(change.dropped, [](const wwtools::DroppedReference& reference) {
                return reference.fix != wwtools::ReferenceFix::Kept;
            });
            if (dropped > 0) {
                text += ChangesView::tr(" · убрано ссылок на него: %1").arg(dropped);
            }
            return text;
        }
    }
    return {};
}

QString change_text(const wwtools::Workspace& workspace, const wwtools::Change& change) {
    if (change.kind == wwtools::ChangeKind::Structure) {
        return structure_text(workspace, change);
    }
    if (change.kind == wwtools::ChangeKind::Field) {
        return ChangesView::tr("%1 · %2: %3 → %4")
            .arg(field_owner(*change.field), qs(change.field->name()), qs(wwiser::python_str(change.original_value)),
                 qs(wwiser::python_str(change.value)));
    }
    QString text = ChangesView::tr("%1.wem → %2  (%3 → %4)")
                       .arg(change.location.id)
                       .arg(qs(change.source.filename()), qs(wwtools::size_text(change.original.size())),
                            qs(wwtools::size_text(change.replacement.size())));
    if (change.location.prefetch) {
        text += ChangesView::tr(", в банке только начало");
    }
    if (change.file.kind == wwtools::FileKind::Package) {
        text += QStringLiteral(" · ") + qs(workspace.location_name(change.location));
    }
    return text;
}

QString issue_text(const wwtools::Workspace& workspace, const wwtools::Issue& issue) {
    const auto& change = workspace.changes()[issue.change];
    const QString wem = QStringLiteral("%1.wem").arg(change.location.id);
    switch (issue.kind) {
        case wwtools::IssueKind::NotWem:
            return ChangesView::tr("%1: %2 — не RIFF .wem, игра его не прочитает")
                .arg(wem, qs(change.source.filename()));
        case wwtools::IssueKind::CodecChanged:
            return ChangesView::tr("%1: кодек %2 вместо %3").arg(wem, qs(issue.after->codec()), qs(issue.before->codec()));
        case wwtools::IssueKind::ChannelsChanged:
            return ChangesView::tr("%1: каналов %2 вместо %3")
                .arg(wem)
                .arg(issue.after->channels)
                .arg(issue.before->channels);
        case wwtools::IssueKind::SampleRateChanged:
            return ChangesView::tr("%1: %2 Гц вместо %3 Гц")
                .arg(wem)
                .arg(issue.after->sample_rate)
                .arg(issue.before->sample_rate);
        case wwtools::IssueKind::StreamedPartMissing:
            return ChangesView::tr("%1: банк хранит только начало звука, остальное — в потоковом файле. Откройте "
                                   ".pck или .wem с ним, иначе мод будет неполным")
                .arg(wem);
    }
    return {};
}

}  // namespace

ChangesView::ChangesView(Session& session, QWidget* parent) : QWidget(parent), session_(session) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(make_list(), 1);
    layout->addWidget(make_options());

    load_settings();
    refresh();
}

QWidget* ChangesView::make_list() {
    auto* panel = new QWidget(this);
    summary_ = new QLabel(panel);
    summary_->setObjectName(QStringLiteral("muted"));
    summary_->setWordWrap(true);

    changes_ = new QTreeWidget(panel);
    changes_->setColumnCount(2);
    changes_->setHeaderHidden(true);
    changes_->header()->setStretchLastSection(false);
    changes_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    changes_->header()->setSectionResizeMode(1, QHeaderView::Fixed);
    changes_->setColumnWidth(1, 110);
    changes_->setRootIsDecorated(true);
    changes_->setSelectionMode(QAbstractItemView::NoSelection);

    issues_ = new QListWidget(panel);
    issues_->setWordWrap(true);
    issues_->setMaximumHeight(96);

    // Shown only when there is something to check.
    checks_ = new QWidget(panel);
    auto* checks_layout = new QVBoxLayout(checks_);
    checks_layout->setContentsMargins(0, 0, 0, 0);
    checks_layout->setSpacing(4);
    checks_layout->addWidget(section(tr("Проверка перед сохранением")));
    checks_layout->addWidget(list_block(issues_, checks_));

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(summary_);
    layout->addWidget(list_block(changes_, panel), 1);
    layout->addWidget(checks_);
    return panel;
}

QWidget* ChangesView::make_options() {
    auto* panel = new QWidget(this);

    target_ = new QComboBox(panel);
    target_->addItem(tr("В папку мода"));
    target_->addItem(tr("Поверх оригиналов (рядом .bak)"));

    folder_ = new QLineEdit(panel);
    folder_->setPlaceholderText(tr("Папка мода"));
    browse_ = new QPushButton(icons::get(QStringLiteral("open")), QString(), panel);
    browse_->setToolTip(tr("Выбрать папку"));
    auto* folder_row = new QHBoxLayout();
    folder_row->addWidget(folder_, 1);
    folder_row->addWidget(browse_);

    keep_structure_ = new QCheckBox(tr("Сохранить структуру папок игры"), panel);
    verify_ = new QCheckBox(tr("Перечитать файлы после записи"), panel);
    save_ = new QPushButton(icons::get(QStringLiteral("save")), QString(), panel);
    save_->setDefault(true);
    save_->setObjectName(QStringLiteral("primaryButton"));
    save_->setCursor(Qt::PointingHandCursor);

    // Folded: the button says where the files go, a click shows the options.
    target_group_ = new QGroupBox(tr("Куда сохранить"), panel);
    target_group_->hide();
    auto* target_layout = new QVBoxLayout(target_group_);
    target_layout->setContentsMargins(10, 0, 10, 8);
    target_layout->addWidget(target_);
    target_layout->addLayout(folder_row);
    target_layout->addWidget(keep_structure_);
    target_layout->addWidget(verify_);

    where_ = chip(QString(), panel);
    where_->setIcon(icons::get(QStringLiteral("open-folder")));
    where_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    where_->setToolTip(tr("Куда и как сохранить"));
    auto* save_row = new QHBoxLayout();
    save_row->setSpacing(6);
    save_row->addWidget(where_);
    save_row->addWidget(save_, 1);

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(target_group_);
    layout->addLayout(save_row);

    const auto changed = [this] {
        folder_->setEnabled(!in_place());
        browse_->setEnabled(!in_place());
        keep_structure_->setEnabled(!in_place());
        store_settings();
        fill_outputs();
    };
    connect(where_, &QToolButton::toggled, target_group_, &QWidget::setVisible);
    connect(target_, &QComboBox::currentIndexChanged, this, changed);
    connect(folder_, &QLineEdit::textChanged, this, changed);
    connect(keep_structure_, &QCheckBox::toggled, this, changed);
    connect(verify_, &QCheckBox::toggled, this, changed);
    connect(browse_, &QPushButton::clicked, this, &ChangesView::choose_folder);
    connect(save_, &QPushButton::clicked, this, &ChangesView::save);
    return panel;
}

void ChangesView::load_settings() {
    const QSettings& settings = wwgui::settings();
    {
        // the handlers store the settings: not before all of them are read
        const QSignalBlocker block_target(target_), block_path(folder_), block_structure(keep_structure_),
            block_verify(verify_);
        target_->setCurrentIndex(settings.value(kTargetKey, false).toBool() ? 1 : 0);
        folder_->setText(settings.value(kFolderKey).toString());
        keep_structure_->setChecked(settings.value(kStructureKey, true).toBool());
        verify_->setChecked(settings.value(kVerifyKey, true).toBool());
    }
    folder_->setEnabled(!in_place());
    browse_->setEnabled(!in_place());
    keep_structure_->setEnabled(!in_place());
}

bool ChangesView::in_place() const {
    return target_->currentIndex() == 1;
}

void ChangesView::store_settings() const {
    QSettings& settings = wwgui::settings();
    settings.setValue(kTargetKey, in_place());
    settings.setValue(kFolderKey, folder_->text());
    settings.setValue(kStructureKey, keep_structure_->isChecked());
    settings.setValue(kVerifyKey, verify_->isChecked());
}

void ChangesView::choose_folder() {
    const QString folder = QFileDialog::getExistingDirectory(this, tr("Папка мода"), folder_->text());
    if (!folder.isEmpty()) {
        folder_->setText(QDir::toNativeSeparators(folder));
    }
}

wwtools::SaveOptions ChangesView::options() const {
    wwtools::SaveOptions options;
    options.target = in_place() ? wwtools::SaveTarget::InPlace : wwtools::SaveTarget::ModFolder;
    options.folder = to_path(QDir::fromNativeSeparators(folder_->text().trimmed()));
    options.keep_structure = keep_structure_->isChecked();
    options.verify = verify_->isChecked();
    return options;
}

void ChangesView::refresh() {
    fill_changes();
    fill_issues();
    fill_outputs();
}

void ChangesView::fill_changes() {
    const auto& workspace = session_.workspace();
    const auto& changes = workspace.changes();
    changes_->clear();
    const auto files = workspace.changed_files();
    summary_->setText(changes.empty()
                          ? tr("Изменений нет. Перетащите .wem на звук или правьте поля в Редакторе свойств.")
                          : tr("Изменений: %1 в %2 файл(ах)").arg(changes.size()).arg(files.size()));
    checks_->setVisible(!changes.empty());
    for (const auto& file : files) {
        auto* group = new QTreeWidgetItem(changes_);
        int count = 0;
        for (std::size_t i = 0; i < changes.size(); ++i) {
            if (!(changes[i].file == file)) {
                continue;
            }
            ++count;
            auto* item = new QTreeWidgetItem(group);
            item->setText(0, change_text(workspace, changes[i]));
            item->setToolTip(0, qs(changes[i].source));
            auto* revert = new QPushButton(icons::get(QStringLiteral("undo")), tr("Откатить"));
            if (const auto blocker = workspace.revert_blocker(i)) {
                // A structure change keeps the tree of the edits before it.
                revert->setEnabled(false);
                revert->setToolTip(tr("Сначала откатите более позднее изменение этого банка:\n%1")
                                       .arg(change_text(workspace, changes[*blocker])));
            }
            // queued: the refresh after the revert deletes this button
            connect(revert, &QPushButton::clicked, this, [this, i] { session_.revert(i); }, Qt::QueuedConnection);
            changes_->setItemWidget(item, 1, revert);
        }
        if (file.kind == wwtools::FileKind::Package) {
            count += add_new_media(group, file);
            add_packed_copies(group, file);
        }
        group->setText(0, count == 0 ? tr("%1  ·  копия банка").arg(qs(workspace.file_name(file)))
                                     : tr("%1  ·  %2 изм.").arg(qs(workspace.file_name(file))).arg(count));
        group->setForeground(0, colors::modified());
        group->setIcon(0, icons::get(icons::file_icon(file.kind)));
        group->setToolTip(0, qs(workspace.input(file).file));
        group->setExpanded(true);
    }
}

// .wem that new sounds of a bank stream from the package; reverted with them.
int ChangesView::add_new_media(QTreeWidgetItem* group, wwtools::FileRef package) {
    const auto& workspace = session_.workspace();
    int count = 0;
    for (const auto& change : workspace.changes()) {
        if (!change.added_media || !(change.added_media->file == package)) {
            continue;
        }
        auto* item = new QTreeWidgetItem(group);
        item->setText(0, tr("Новый %1.wem звука %2 (%3)")
                             .arg(change.added_media->id)
                             .arg(change.object)
                             .arg(qs(wwtools::size_text(change.added_media->size))));
        item->setToolTip(0, tr("Откат — у правки банка %1").arg(qs(workspace.file_name(change.file))));
        ++count;
    }
    return count;
}

// A package saved for the copies of changed banks it holds.
void ChangesView::add_packed_copies(QTreeWidgetItem* group, wwtools::FileRef package) {
    const auto& workspace = session_.workspace();
    for (const auto& entry : workspace.packages()[package.index].package->entries(wwiser::PackageTable::Banks)) {
        if (workspace.packed_copy_changed(package.index, entry)) {
            const auto bank = *workspace.packed_bank(package.index, entry);
            auto* item = new QTreeWidgetItem(group);
            item->setText(0, tr("Копия %1 обновится при сохранении").arg(qs(workspace.banks()[bank].root->filename())));
            item->setToolTip(0, tr("Пакет хранит копию банка: игра может загрузить и её. Откат — у правок банка."));
        }
    }
}

void ChangesView::fill_issues() {
    const auto& workspace = session_.workspace();
    issues_->clear();
    if (workspace.changes().empty()) {
        return;
    }
    const auto issues = workspace.check();
    for (const auto& issue : issues) {
        auto* item = new QListWidgetItem(QStringLiteral("⚠  ") + issue_text(workspace, issue), issues_);
        item->setForeground(issue.kind == wwtools::IssueKind::NotWem ? colors::error() : colors::modified());
    }
    if (issues.empty()) {
        const bool media = std::ranges::any_of(workspace.changes(), [](const wwtools::Change& change) {
            return change.kind == wwtools::ChangeKind::Media;
        });
        auto* item = new QListWidgetItem(media ? tr("✓  Новые .wem того же формата, что и оригиналы")
                                               : tr("✓  Замечаний нет"),
                                         issues_);
        item->setForeground(colors::added());
    }
}

void ChangesView::fill_outputs() {
    const auto& workspace = session_.workspace();
    const auto files = workspace.changed_files();
    const auto settings = options();
    QStringList lines;
    for (const auto& file : files) {
        // zero-width spaces let the label break long paths at the separators
        lines << QDir::toNativeSeparators(qs(workspace.output_path(file, settings)))
                     .replace(QLatin1Char('\\'), QStringLiteral("\\​"));
    }
    const bool no_folder = settings.target == wwtools::SaveTarget::ModFolder && settings.folder.empty();
    where_->setText(in_place()  ? tr("Поверх оригиналов")
                    : no_folder ? tr("Папка мода не выбрана")
                                : tr("В %1").arg(qs(settings.folder.filename())));
    // The paths are long for the panel: they are on the button.
    save_->setToolTip(files.empty() ? QString()
                      : no_folder   ? tr("Выберите папку мода")
                                    : tr("Будут записаны:\n%1").arg(lines.join(QLatin1Char('\n'))));
    save_->setText(files.empty() ? tr("Сохранить") : tr("Сохранить файлов: %1").arg(files.size()));
    save_->setEnabled(!files.empty());
}

bool ChangesView::save() {
    const auto& workspace = session_.workspace();
    if (workspace.changes().empty()) {
        return false;
    }
    if (!in_place() && folder_->text().trimmed().isEmpty()) {
        where_->setChecked(true);
        choose_folder();
        if (folder_->text().trimmed().isEmpty()) {
            return false;
        }
    }
    const bool has_errors = std::ranges::any_of(
        workspace.check(), [](const wwtools::Issue& issue) { return issue.kind == wwtools::IssueKind::NotWem; });
    if (has_errors && QMessageBox::question(this, tr("Сохранение"),
                                            tr("Некоторые новые файлы — не .wem. Всё равно сохранить?")) !=
                          QMessageBox::Yes) {
        return false;
    }
    if (in_place() &&
        QMessageBox::question(this, tr("Сохранение"),
                              tr("Записать поверх оригиналов? Копия каждого файла останется рядом с "
                                 "расширением .bak.")) != QMessageBox::Yes) {
        return false;
    }
    const auto report = session_.save(options());
    if (!report.errors.empty()) {
        QStringList errors;
        for (const auto& error : report.errors) {
            errors << qs(error);
        }
        QMessageBox::warning(this, tr("Сохранение"), errors.join(QLatin1Char('\n')));
        return false;
    }
    session_.log(wwiser::LogLevel::Info, tr("Сохранено файлов: %1").arg(report.written.size()));
    return true;
}

}  // namespace wwgui
