#include "changes_view.h"

#include "application.h"
#include "blocks.h"
#include "buttons.h"
#include "gui_text.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/node_text.h"
#include "icons/icons.h"

#include <wwiser/hierarchy.h>
#include <wwiser/references.h>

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
#include <optional>

namespace wq::gui {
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

constexpr int kChangeRole = Qt::UserRole;  // the index of the change of a row

// The HIRC object (or chunk) a field belongs to.
const wwiser::Object* field_owner(const wwiser::Field& field) {
    for (const wwiser::Node* up = field.parent(); up; up = up->parent()) {
        const auto* parent = up->parent();
        if (up->kind() == wwiser::NodeKind::Object &&
            (!parent || parent->kind() == wwiser::NodeKind::Root || parent->name() == "listLoadedItem")) {
            return static_cast<const wwiser::Object*>(up);
        }
    }
    return nullptr;
}

QString owner_text(const wwiser::Object* object) {
    if (!object) {
        return {};
    }
    const auto* id = wwiser::Hierarchy::id_field(*object);
    return id ? QStringLiteral("%1 %2").arg(qs(wq::object_kind(*object)), qs(wwiser::python_str(id->value())))
              : qs(object->name());
}

// The object with this id in the bank as it is now: a structure change parses
// the bank again, the fields of the changes before it stay in the old tree.
const wwiser::Object* bank_object(const wq::Workspace& workspace, wq::FileRef file, std::int64_t id) {
    if (file.kind != wq::FileKind::Bank) {
        return nullptr;
    }
    for (const auto* object : wwiser::hirc_items(*workspace.banks()[file.index].root)) {
        if (wwiser::Hierarchy::id(*object) == id) {
            return object;
        }
    }
    return nullptr;
}

std::optional<Target> bank_target(const wq::Workspace& workspace, wq::FileRef file) {
    if (file.kind != wq::FileKind::Bank) {
        return std::nullopt;
    }
    Target target;
    target.kind = Target::Kind::Bank;
    target.bank = workspace.banks()[file.index].root.get();
    return target;
}

// What a change edited: the object of a field (its bank for a chunk field),
// the sound added or the container it was removed from, the replaced .wem.
std::optional<Target> change_target(const wq::Workspace& workspace, const wq::Change& change) {
    const wwiser::Object* object = nullptr;
    switch (change.kind) {
        case wq::ChangeKind::Media:
            return Target::of_media(change.location.id, change.location.file.kind == wq::FileKind::Bank
                                                            ? workspace.banks()[change.location.file.index].root.get()
                                                            : nullptr);
        case wq::ChangeKind::Field: {
            const auto* owner = field_owner(*change.field);
            const auto id = owner ? wwiser::Hierarchy::id(*owner) : std::nullopt;
            object = id ? bank_object(workspace, change.file, *id) : nullptr;
            break;
        }
        case wq::ChangeKind::Structure:
            if (change.structure == wq::StructureEdit::VariantAdded) {
                object = bank_object(workspace, change.file, change.object);
            }
            if (!object) {
                object = bank_object(workspace, change.file, change.container);
            }
            break;
    }
    return object ? Target::of_object(*object) : bank_target(workspace, change.file);
}

// The values of a decision tree path: "a · any · c".
QString path_text(const wq::Workspace& workspace, const std::vector<std::int64_t>& keys) {
    QStringList values;
    for (const auto key : keys) {
        values << (key == 0 ? tx(Text::PropsMusicTreeAny) : named_id(workspace.names(), key));
    }
    return values.join(QStringLiteral(" · "));
}

QString structure_text(const wq::Workspace& workspace, const wq::Change& change) {
    switch (change.structure) {
        case wq::StructureEdit::VariantAdded: {
            QString text = tx(Text::ChangesNewSoundInContainerWem)
                               .arg(change.object)
                               .arg(change.container)
                               .arg(change.media)
                               .arg(qs(change.source.filename()), qs(wq::size_text(change.replacement.size())));
            if (change.added_media) {
                text += tx(Text::ChangesPlaceIn).arg(qs(workspace.location_name(*change.added_media)));
            }
            if (change.switch_id) {
                text += tx(Text::ChangesOnSwitch).arg(*change.switch_id);
            }
            return text;
        }
        case wq::StructureEdit::VariantRemoved: {
            QString text =
                tx(Text::CommonRemovedFromContainer).arg(change.object).arg(change.container);
            const auto dropped = std::ranges::count_if(change.dropped, [](const wwiser::DroppedReference& reference) {
                return reference.fix != wwiser::ReferenceFix::Kept;
            });
            if (dropped > 0) {
                text += tx(Text::ChangesReferencesToItRemoved).arg(dropped);
            }
            return text;
        }
        case wq::StructureEdit::SwitchMoved: {
            const auto value = [&](std::int64_t id) {
                return id != 0 ? named_id(workspace.names(), id) : QStringLiteral("—");
            };
            return tx(Text::ChangesSwitchMoved)
                .arg(named_id(workspace.names(), change.object), named_id(workspace.names(), change.container),
                     value(change.from_switch), value(change.switch_id.value_or(0)));
        }
        case wq::StructureEdit::RuleCopied:
            return tx(Text::ChangesRuleCopied).arg(change.rule + 1).arg(named_id(workspace.names(), change.container));
        case wq::StructureEdit::RuleRemoved:
            return tx(Text::ChangesRuleRemoved).arg(change.rule + 1).arg(named_id(workspace.names(), change.container));
        case wq::StructureEdit::PathAdded:
            return tx(Text::ChangesPathAdded)
                .arg(named_id(workspace.names(), change.container), path_text(workspace, change.keys),
                     named_id(workspace.names(), change.object));
        case wq::StructureEdit::PathMoved:
            return tx(Text::ChangesPathMoved)
                .arg(named_id(workspace.names(), change.container), path_text(workspace, change.from_keys),
                     path_text(workspace, change.keys));
        case wq::StructureEdit::PathRemoved:
            return tx(Text::ChangesPathRemoved)
                .arg(named_id(workspace.names(), change.container), path_text(workspace, change.keys));
    }
    return {};
}

QString change_text(const wq::Workspace& workspace, const wq::Change& change) {
    if (change.kind == wq::ChangeKind::Structure) {
        return structure_text(workspace, change);
    }
    if (change.kind == wq::ChangeKind::Field) {
        return QStringLiteral("%1 · %2: %3 → %4")
            .arg(owner_text(field_owner(*change.field)), qs(change.block ? change.block->name : change.field->name()),
                 qs(wwiser::python_str(change.original_value)), qs(wwiser::python_str(change.value)));
    }
    QString text = tx(Text::ChangesWemReplaced)
                       .arg(change.location.id)
                       .arg(qs(change.source.filename()), qs(wq::size_text(change.original.size())),
                            qs(wq::size_text(change.replacement.size())));
    if (change.location.prefetch) {
        text += tx(Text::ChangesOnlyTheStartIsInThe);
    }
    if (change.file.kind == wq::FileKind::Package) {
        text += QStringLiteral(" · ") + qs(workspace.location_name(change.location));
    }
    return text;
}

QString issue_text(const wq::Workspace& workspace, const wq::Issue& issue) {
    const auto& change = workspace.changes()[issue.change];
    const QString wem = QStringLiteral("%1.wem").arg(change.location.id);
    switch (issue.kind) {
        case wq::IssueKind::NotWem:
            return tx(Text::ChangesIsNotARIFFWemThe)
                .arg(wem, qs(change.source.filename()));
        case wq::IssueKind::CodecChanged:
            return tx(Text::ChangesCodecInsteadOf).arg(wem, qs(issue.after->codec()), qs(issue.before->codec()));
        case wq::IssueKind::ChannelsChanged:
            return tx(Text::ChangesChannelsInsteadOf)
                .arg(wem)
                .arg(issue.after->channels)
                .arg(issue.before->channels);
        case wq::IssueKind::SampleRateChanged:
            return tx(Text::ChangesHzInsteadOfHz)
                .arg(wem)
                .arg(issue.after->sample_rate)
                .arg(issue.before->sample_rate);
        case wq::IssueKind::StreamedPartMissing:
            return tx(Text::ChangesTheBankHoldsOnlyTheStart)
                .arg(wem);
        case wq::IssueKind::FirstStreamedInBank:
            return tx(Text::ChangesFirstStreamedInBank)
                .arg(QStringLiteral("%1.wem").arg(change.media), qs(workspace.file_name(change.file)));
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
    changes_->setSelectionMode(QAbstractItemView::SingleSelection);
    connect(changes_, &QTreeWidget::itemClicked, this, &ChangesView::show_change);

    issues_ = new QListWidget(panel);
    issues_->setWordWrap(true);
    issues_->setMaximumHeight(96);

    // Shown only when there is something to check.
    checks_ = new QWidget(panel);
    auto* checks_layout = new QVBoxLayout(checks_);
    checks_layout->setContentsMargins(0, 0, 0, 0);
    checks_layout->setSpacing(4);
    checks_layout->addWidget(section(tx(Text::ChangesCheckBeforeSaving)));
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
    target_->addItem(tx(Text::ChangesToAModFolder));
    target_->addItem(tx(Text::ChangesOverTheOriginalsBakNextTo));

    folder_ = new QLineEdit(panel);
    folder_->setPlaceholderText(tx(Text::ChangesModFolder));
    browse_ = new QPushButton(icons::get(QStringLiteral("open")), QString(), panel);
    browse_->setToolTip(tx(Text::ChangesSelectFolder));
    auto* folder_row = new QHBoxLayout();
    folder_row->addWidget(folder_, 1);
    folder_row->addWidget(browse_);

    keep_structure_ = new QCheckBox(tx(Text::ChangesKeepTheGamesFolderStructure), panel);
    verify_ = new QCheckBox(tx(Text::ChangesReloadTheFilesAfterWriting), panel);
    save_ = new QPushButton(icons::get(QStringLiteral("save")), QString(), panel);
    save_->setDefault(true);
    save_->setObjectName(QStringLiteral("primaryButton"));
    save_->setCursor(Qt::PointingHandCursor);

    // Folded: the button says where the files go, a click shows the options.
    target_group_ = new QGroupBox(tx(Text::ChangesWhereToSave), panel);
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
    where_->setToolTip(tx(Text::ChangesWhereAndHowToSave));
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
    const QSettings& settings = wq::gui::settings();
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
    QSettings& settings = wq::gui::settings();
    settings.setValue(kTargetKey, in_place());
    settings.setValue(kFolderKey, folder_->text());
    settings.setValue(kStructureKey, keep_structure_->isChecked());
    settings.setValue(kVerifyKey, verify_->isChecked());
}

void ChangesView::choose_folder() {
    const QString folder = QFileDialog::getExistingDirectory(this, tx(Text::ChangesModFolder), folder_->text());
    if (!folder.isEmpty()) {
        folder_->setText(QDir::toNativeSeparators(folder));
    }
}

wq::SaveOptions ChangesView::options() const {
    wq::SaveOptions options;
    options.target = in_place() ? wq::SaveTarget::InPlace : wq::SaveTarget::ModFolder;
    options.folder = to_path(QDir::fromNativeSeparators(folder_->text().trimmed()));
    options.keep_structure = keep_structure_->isChecked();
    options.verify = verify_->isChecked();
    return options;
}

void ChangesView::show_change(const QTreeWidgetItem* item) {
    const QVariant index = item->data(0, kChangeRole);
    const auto& workspace = session_.workspace();
    if (!index.isValid() || index.value<std::size_t>() >= workspace.changes().size()) {
        return;
    }
    if (const auto target = change_target(workspace, workspace.changes()[index.value<std::size_t>()])) {
        emit selected(*target);
    }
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
                          ? tx(Text::ChangesNoChangesDropAWemOn)
                          : tx(Text::ChangesChangesInFileS).arg(changes.size()).arg(files.size()));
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
            item->setData(0, kChangeRole, QVariant::fromValue(i));
            auto* revert = new QPushButton(icons::get(QStringLiteral("undo")), tx(Text::ChangesRevert));
            if (const auto blocker = workspace.revert_blocker(i)) {
                // A structure change keeps the tree of the edits before it.
                revert->setEnabled(false);
                revert->setToolTip(tx(Text::ChangesFirstRevertTheLaterChangeOf)
                                       .arg(change_text(workspace, changes[*blocker])));
            }
            // queued: the refresh after the revert deletes this button
            connect(revert, &QPushButton::clicked, this, [this, i] { session_.revert(i); }, Qt::QueuedConnection);
            changes_->setItemWidget(item, 1, revert);
        }
        bool home_banks = false;  // banks opened from the package, not copies
        if (file.kind == wq::FileKind::Package) {
            count += add_new_media(group, file);
            home_banks = add_packed_copies(group, file);
        }
        group->setText(0, count > 0     ? tx(Text::ChangesChanges).arg(qs(workspace.file_name(file))).arg(count)
                          : home_banks ? tx(Text::ChangesBankInPackage).arg(qs(workspace.file_name(file)))
                                       : tx(Text::ChangesBankCopy).arg(qs(workspace.file_name(file))));
        group->setForeground(0, colors::modified());
        group->setIcon(0, icons::get(icons::file_icon(file.kind)));
        const auto home = file.kind == wq::FileKind::Bank ? workspace.home_package(file.index) : std::nullopt;
        group->setToolTip(0, home ? tx(Text::ExplorerOnlyInPackageSavedIntoIt)
                                        .arg(qs(workspace.file_name({wq::FileKind::Package, *home})))
                                        .trimmed()
                                  : qs(workspace.input(file).file));
        group->setExpanded(true);
    }
}

// .wem that new sounds of a bank stream from the package; reverted with them.
int ChangesView::add_new_media(QTreeWidgetItem* group, wq::FileRef package) {
    const auto& workspace = session_.workspace();
    int count = 0;
    for (const auto& change : workspace.changes()) {
        if (!change.added_media || !(change.added_media->file == package)) {
            continue;
        }
        auto* item = new QTreeWidgetItem(group);
        item->setText(0, tx(Text::ChangesNewWemOfSound)
                             .arg(change.added_media->id)
                             .arg(change.object)
                             .arg(qs(wq::size_text(change.added_media->size))));
        item->setToolTip(0, tx(Text::ChangesRevertedWithTheEditOfBank).arg(qs(workspace.file_name(change.file))));
        ++count;
    }
    return count;
}

// A package saved for the copies of changed banks it holds, or the changed
// banks opened from it (then true).
bool ChangesView::add_packed_copies(QTreeWidgetItem* group, wq::FileRef package) {
    const auto& workspace = session_.workspace();
    bool home_banks = false;
    for (const auto& entry : workspace.packages()[package.index].package->entries(wwiser::PackageTable::Banks)) {
        if (workspace.packed_copy_changed(package.index, entry)) {
            const auto bank = *workspace.packed_bank(package.index, entry);
            auto* item = new QTreeWidgetItem(group);
            const auto& opened = workspace.banks()[bank];
            home_banks = home_banks || opened.in_package;
            item->setText(0, (opened.in_package ? tx(Text::ChangesBankIsWrittenIntoThePackage)
                                                : tx(Text::ChangesTheCopyOfIsUpdatedOn))
                                 .arg(qs(opened.root->filename())));
            if (!opened.in_package) {
                item->setToolTip(0, tx(Text::ChangesThePackageHoldsACopyOf));
            }
        }
    }
    return home_banks;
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
        item->setForeground(issue.kind == wq::IssueKind::NotWem ? colors::error() : colors::modified());
    }
    if (issues.empty()) {
        const bool media = std::ranges::any_of(workspace.changes(), [](const wq::Change& change) {
            return change.kind == wq::ChangeKind::Media;
        });
        auto* item = new QListWidgetItem(media ? tx(Text::ChangesNewWemHaveTheSameFormat)
                                               : tx(Text::ChangesNoRemarks),
                                         issues_);
        item->setForeground(colors::added());
    }
}

void ChangesView::fill_outputs() {
    const auto& workspace = session_.workspace();
    const auto files = workspace.saved_files();
    const auto settings = options();
    QStringList lines;
    for (const auto& file : files) {
        // zero-width spaces let the label break long paths at the separators
        lines << QDir::toNativeSeparators(qs(workspace.output_path(file, settings)))
                     .replace(QLatin1Char('\\'), QStringLiteral("\\​"));
    }
    const bool no_folder = settings.target == wq::SaveTarget::ModFolder && settings.folder.empty();
    where_->setText(in_place()  ? tx(Text::ChangesOverTheOriginals)
                    : no_folder ? tx(Text::ChangesNoModFolderSelected)
                                : tx(Text::ChangesSaveTo).arg(qs(settings.folder.filename())));
    // The paths are long for the panel: they are on the button.
    save_->setToolTip(files.empty() ? QString()
                      : no_folder   ? tx(Text::ChangesSelectTheModFolder)
                                    : tx(Text::ChangesToBeWritten).arg(lines.join(QLatin1Char('\n'))));
    save_->setText(files.empty() ? tx(Text::ChangesSave) : tx(Text::ChangesSaveFiles).arg(files.size()));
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
        workspace.check(), [](const wq::Issue& issue) { return issue.kind == wq::IssueKind::NotWem; });
    if (has_errors && QMessageBox::question(this, tx(Text::ChangesSaving),
                                            tx(Text::ChangesSomeNewFilesAreNotWem)) !=
                          QMessageBox::Yes) {
        return false;
    }
    if (in_place() &&
        QMessageBox::question(this, tx(Text::ChangesSaving),
                              tx(Text::ChangesWriteOverTheOriginalsACopy)) != QMessageBox::Yes) {
        return false;
    }
    const auto report = session_.save(options());
    if (!report.errors.empty()) {
        QStringList errors;
        for (const auto& error : report.errors) {
            errors << qs(error);
        }
        QMessageBox::warning(this, tx(Text::ChangesSaving), errors.join(QLatin1Char('\n')));
        return false;
    }
    session_.log(wwiser::LogLevel::Info, tx(Text::ChangesFilesSaved).arg(report.written.size()));
    return true;
}

}  // namespace wq::gui
