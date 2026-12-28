#include "changes_view.h"

#include "application.h"
#include "blocks.h"
#include "gui_text.h"
#include "param_names.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"
#include "style_parts.h"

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
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

namespace wq::gui {
namespace {

constexpr int kChangeRole = Qt::UserRole;  // the index of the change of a row
constexpr int kIssueRows = 4;              // shown at once, the rest scroll

class ExportFolderButton final : public QPushButton {
public:
    explicit ExportFolderButton(QWidget* parent) : QPushButton(parent) {
        setObjectName(QStringLiteral("chip"));
        setAutoDefault(false);
        setCheckable(true);
        setCursor(Qt::PointingHandCursor);
        setIcon(icons::get(QStringLiteral("open-folder")));
        setFixedHeight(style_parts::pill_height(fontMetrics()));
        setSizePolicy(QSizePolicy::Ignored, sizePolicy().verticalPolicy());
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QStyleOptionButton option;
        initStyleOption(&option);
        const auto contents = style()->subElementRect(QStyle::SE_PushButtonContents, &option, this);
        const int text_width = contents.width() - option.iconSize.width() - 4;  // Qt's icon-to-text gap
        option.text = option.fontMetrics.elidedText(option.text, Qt::ElideRight, text_width, Qt::TextShowMnemonic);

        QStylePainter painter(this);
        painter.drawControl(QStyle::CE_PushButton, option);
    }
};

// As high as its rows, up to `rows` of them; the rows are one line each.
void fit_rows(QTreeWidget* list, int rows) {
    list->ensurePolished();  // the style sheet's padding is part of the frame
    const int chrome = list->height() - list->contentsRect().height();
    const int shown = std::min(list->topLevelItemCount(), rows);
    list->setFixedHeight(chrome + (shown > 0 ? shown * list->sizeHintForRow(0) : 0));
}

QToolButton* row_button(const QString& icon, const QString& tip, QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setIcon(icons::get(icon));
    button->setAutoRaise(true);
    button->setToolTip(tip);
    return button;
}

// The object with this id in the bank as it is now: a structure change parses
// the bank again.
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
        case wq::ChangeKind::Field:
            object = change.owner_id ? bank_object(workspace, change.file, *change.owner_id) : nullptr;
            break;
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
            QString text = tx(Text::CommonRemovedFromContainer).arg(change.object).arg(change.container);
            const auto dropped = std::ranges::count_if(change.dropped, [](const wwiser::DroppedReference& reference) {
                return reference.fix != wwiser::ReferenceFix::Kept;
            });
            if (dropped > 0) {
                text += tx(Text::ChangesReferencesToItRemoved).arg(dropped);
            }
            return text;
        }
        case wq::StructureEdit::UnusedMediaRemoved: return tx(Text::ChangesUnusedMediaRemoved).arg(change.media);
        case wq::StructureEdit::MatrixReverb:
            return tx(Text::ChangesMatrixReverb).arg(named_id(workspace.names(), change.container));
        case wq::StructureEdit::ReflectCurve:
            return tx(Text::ChangesReflectCurve).arg(named_id(workspace.names(), change.container));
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
        case wq::StructureEdit::PropAdded:
            return tx(Text::ChangesPropAdded)
                .arg(named_id(workspace.names(), change.container), param_label(change.field_name),
                     qs(wwiser::python_str(change.value)));
        case wq::StructureEdit::PropRemoved:
            return tx(Text::ChangesPropRemoved)
                .arg(named_id(workspace.names(), change.container), param_label(change.field_name));
        case wq::StructureEdit::RangeAdded:
            return tx(Text::ChangesRangeAdded)
                .arg(named_id(workspace.names(), change.container), param_label(change.field_name),
                     qs(wwiser::python_str(change.value)), qs(wwiser::python_str(change.other_value)));
        case wq::StructureEdit::PointAdded:
            return tx(Text::ChangesPointAdded)
                .arg(named_id(workspace.names(), change.container), qs(wwiser::python_str(change.value)));
        case wq::StructureEdit::PointRemoved:
            return tx(Text::ChangesPointRemoved)
                .arg(named_id(workspace.names(), change.container))
                .arg(change.index + 1);
        case wq::StructureEdit::TrackChildAdded:
        case wq::StructureEdit::TrackChildRemoved:
            return tx(change.structure == wq::StructureEdit::TrackChildAdded ? Text::ChangesTrackChildAdded
                                                                             : Text::ChangesTrackChildRemoved)
                .arg(named_id(workspace.names(), change.container))
                .arg(change.index + 1)
                .arg(named_id(workspace.names(), change.object));
        case wq::StructureEdit::ChildMoved: {
            QString text =
                tx(Text::ChangesChildMoved)
                    .arg(named_id(workspace.names(), change.object), named_id(workspace.names(), change.from_container),
                         named_id(workspace.names(), change.container));
            if (change.switch_id) {
                text += tx(Text::ChangesPlayedBySwitch).arg(named_id(workspace.names(), *change.switch_id));
            }
            return text;
        }
    }
    return {};
}

QString change_text(const wq::Workspace& workspace, const wq::Change& change) {
    if (change.kind == wq::ChangeKind::Structure) {
        return structure_text(workspace, change);
    }
    if (change.kind == wq::ChangeKind::Field) {
        return QStringLiteral("%1 · %2: %3 → %4")
            .arg(qs(change.owner), qs(change.field_name), qs(wwiser::python_str(change.original_value)),
                 qs(wwiser::python_str(change.value)));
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
    const QString owner = qs(issue.owner.empty() ? change.owner : issue.owner);  // of the source checked
    switch (issue.kind) {
        case wq::IssueKind::NotWem: return tx(Text::ChangesIsNotARIFFWemThe).arg(wem, qs(change.source.filename()));
        case wq::IssueKind::CodecChanged:
            return tx(Text::ChangesCodecInsteadOf).arg(wem, qs(issue.after->codec()), qs(issue.before->codec()));
        case wq::IssueKind::ChannelsChanged:
            return tx(Text::ChangesChannelsInsteadOf).arg(wem).arg(issue.after->channels).arg(issue.before->channels);
        case wq::IssueKind::SampleRateChanged:
            return tx(Text::ChangesHzInsteadOfHz).arg(wem).arg(issue.after->sample_rate).arg(issue.before->sample_rate);
        case wq::IssueKind::StreamedPartMissing: return tx(Text::ChangesTheBankHoldsOnlyTheStart).arg(wem);
        case wq::IssueKind::FirstStreamedInBank:
            return tx(Text::ChangesFirstStreamedInBank)
                .arg(QStringLiteral("%1.wem").arg(change.media), qs(workspace.file_name(change.file)));
        case wq::IssueKind::UnknownValue:
            return tx(Text::ChangesUnknownValue)
                .arg(qs(change.owner), qs(change.field_name), qs(wwiser::python_str(change.value)),
                     qs(wwiser::python_str(change.original_value)));
        case wq::IssueKind::MediaEntryBroken:
            return tx(Text::ChangesMediaEntryBroken)
                .arg(qs(workspace.file_name(change.file)), QString::number(issue.media), QString::number(issue.found),
                     QString::number(issue.expected));
        case wq::IssueKind::SourceMediaMissing:
            return tx(Text::ChangesSourceMediaMissing).arg(owner, QString::number(issue.media));
        case wq::IssueKind::SourceSizeMismatch:
            return tx(Text::ChangesSourceSizeMismatch)
                .arg(owner, QString::number(issue.media), QString::number(issue.found),
                     QString::number(issue.expected));
        case wq::IssueKind::SourceCodecMismatch:
            return tx(Text::ChangesSourceCodecMismatch)
                .arg(owner, QStringLiteral("0x%1").arg(issue.found, 8, 16, QLatin1Char('0')),
                     QString::number(issue.media), qs(issue.after ? issue.after->codec() : std::string_view{}));
        case wq::IssueKind::StreamedSizeOutside:
            return tx(Text::ChangesStreamedSizeOutside)
                .arg(owner, QString::number(issue.media), QString::number(issue.found),
                     QString::number(issue.after ? issue.after->data_offset : 0), QString::number(issue.expected));
        case wq::IssueKind::PrefetchStartMismatch:
            return tx(Text::ChangesPrefetchStartMismatch).arg(owner, QString::number(issue.media));
        case wq::IssueKind::RemovedObjectReferenced:
            return tx(Text::ChangesRemovedObjectReferenced).arg(owner, qs(issue.field)).arg(issue.found);
        case wq::IssueKind::RemovedMediaReferenced:
            return tx(Text::ChangesRemovedMediaReferenced).arg(owner).arg(issue.media);
        case wq::IssueKind::ObjectReferenceUnresolved:
            return tx(Text::ChangesObjectReferenceUnresolved).arg(owner, qs(issue.field)).arg(issue.found);
        case wq::IssueKind::UnusedMedia:
            return tx(Text::ChangesUnusedMedia).arg(issue.media).arg(qs(workspace.location_name(*issue.unused_media)));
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

    set_export_options(wq::SaveOptions{});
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

    // One line per issue, the whole text in its tool tip; a click opens what the change edited.
    issues_ = new QTreeWidget(panel);
    issues_->setColumnCount(2);
    issues_->setHeaderHidden(true);
    issues_->setRootIsDecorated(false);
    issues_->setWordWrap(false);
    issues_->setTextElideMode(Qt::ElideRight);
    issues_->header()->setStretchLastSection(false);
    issues_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    issues_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    issues_->setSelectionMode(QAbstractItemView::SingleSelection);
    connect(issues_, &QTreeWidget::itemClicked, this, &ChangesView::show_change);
    checks_ = list_block(issues_, panel);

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
    add_localized_item(*target_, Text::ChangesToAModFolder);
    add_localized_item(*target_, Text::ChangesOverTheOriginalsBakNextTo);

    folder_ = new QLineEdit(panel);
    localized(folder_, Text::ChangesModFolder, &QLineEdit::setPlaceholderText);
    browse_ = new QPushButton(icons::get(QStringLiteral("open")), QString(), panel);
    localized(browse_, Text::ChangesSelectFolder, &QWidget::setToolTip);
    auto* folder_row = new QHBoxLayout();
    folder_row->addWidget(folder_, 1);
    folder_row->addWidget(browse_);

    keep_structure_ = localized(new QCheckBox(panel), Text::ChangesKeepTheGamesFolderStructure);
    verify_ = localized(new QCheckBox(panel), Text::ChangesReloadTheFilesAfterWriting);
    header_row_ = new QWidget(panel);
    auto* header_layout = new QHBoxLayout(header_row_);
    header_layout->setContentsMargins(0, 0, 0, 0);
    header_layout->addWidget(localized(new QLabel(header_row_), Text::ChangesBankHeaders));
    bank_header_ = new QComboBox(header_row_);
    add_localized_item(*bank_header_, Text::ChangesBankHeaderKeep, static_cast<int>(wq::HeaderMode::Keep));
    add_localized_item(*bank_header_, Text::ChangesBankHeaderEncrypt, static_cast<int>(wq::HeaderMode::Encrypt));
    add_localized_item(*bank_header_, Text::ChangesBankHeaderPlain, static_cast<int>(wq::HeaderMode::Plain));
    header_layout->addWidget(bank_header_, 1);

    header_warning_ = new QLabel(panel);
    header_warning_->setWordWrap(true);
    header_warning_->hide();

    export_ = new QPushButton(icons::get(QStringLiteral("extract")), QString(), panel);
    export_->setDefault(true);
    export_->setObjectName(QStringLiteral("primaryButton"));
    export_->setCursor(Qt::PointingHandCursor);
    export_->setSizePolicy(QSizePolicy::Ignored, export_->sizePolicy().verticalPolicy());

    // Folded: the button says where the files go, a click shows the options.
    target_group_ = localized(new QGroupBox(panel), Text::ChangesExportSettings, &QGroupBox::setTitle);
    target_group_->hide();
    auto* target_layout = new QVBoxLayout(target_group_);
    target_layout->setContentsMargins(10, 0, 10, 8);
    target_layout->addWidget(target_);
    target_layout->addLayout(folder_row);
    target_layout->addWidget(keep_structure_);
    target_layout->addWidget(verify_);
    target_layout->addWidget(header_row_);

    where_ = new ExportFolderButton(panel);
    auto* save_row = new QHBoxLayout();
    save_row->setSpacing(6);
    save_row->addWidget(where_, 1);
    save_row->addWidget(export_, 1);

    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(target_group_);
    layout->addWidget(header_warning_);
    layout->addLayout(save_row);

    const auto changed = [this] {
        folder_->setEnabled(!in_place());
        browse_->setEnabled(!in_place());
        keep_structure_->setEnabled(!in_place());
        fill_outputs();
    };
    connect(where_, &QPushButton::toggled, target_group_, &QWidget::setVisible);
    connect(target_, &QComboBox::currentIndexChanged, this, changed);
    connect(folder_, &QLineEdit::textChanged, this, changed);
    connect(keep_structure_, &QCheckBox::toggled, this, changed);
    connect(verify_, &QCheckBox::toggled, this, changed);
    connect(bank_header_, &QComboBox::currentIndexChanged, this, [this] {
        bank_header_choice_ = selected_header_mode();
        fill_outputs();
    });
    connect(browse_, &QPushButton::clicked, this, &ChangesView::choose_folder);
    connect(export_, &QPushButton::clicked, this, &ChangesView::export_mod);
    connect(&session_, &Session::export_options_set, this, &ChangesView::set_export_options);
    return panel;
}

void ChangesView::set_export_options(const wq::SaveOptions& options) {
    {
        // the handlers refill the outputs: once, when all of them are set
        const QSignalBlocker block_target(target_), block_path(folder_), block_structure(keep_structure_),
            block_verify(verify_);
        target_->setCurrentIndex(options.target == wq::SaveTarget::InPlace ? 1 : 0);
        folder_->setText(options.folder.empty() ? QString() : QDir::toNativeSeparators(qs(options.folder)));
        keep_structure_->setChecked(options.keep_structure);
        verify_->setChecked(options.verify);
    }
    bank_header_choice_ = options.bank_header;
    folder_->setEnabled(!in_place());
    browse_->setEnabled(!in_place());
    keep_structure_->setEnabled(!in_place());
    fill_outputs();
}

bool ChangesView::in_place() const {
    return target_->currentIndex() == 1;
}

wq::HeaderMode ChangesView::selected_header_mode() const {
    return static_cast<wq::HeaderMode>(bank_header_->currentData().toInt());
}

void ChangesView::choose_folder() {
    const QString folder = QFileDialog::getExistingDirectory(this, tx(Text::ChangesModFolder), folder_->text());
    if (!folder.isEmpty()) {
        folder_->setText(QDir::toNativeSeparators(folder));
    }
}

wq::SaveOptions ChangesView::export_options() const {
    wq::SaveOptions options;
    options.target = in_place() ? wq::SaveTarget::InPlace : wq::SaveTarget::ModFolder;
    options.folder = to_path(QDir::fromNativeSeparators(folder_->text().trimmed()));
    options.keep_structure = keep_structure_->isChecked();
    options.verify = verify_->isChecked();
    options.bank_header = bank_header_choice_;
    return options;
}

// Reverts the change on a click, or tells which later change of its bank goes first.
void ChangesView::connect_revert(QAbstractButton* button, std::size_t index, std::optional<std::size_t> blocker) {
    const auto& workspace = session_.workspace();
    if (blocker) {
        // A structure change keeps the tree of the edits before it.
        button->setEnabled(false);
        button->setToolTip(
            tx(Text::ChangesFirstRevertTheLaterChangeOf).arg(change_text(workspace, workspace.changes()[*blocker])));
    }
    // queued: the refresh after the revert deletes this button
    connect(button, &QAbstractButton::clicked, this, [this, index] { session_.revert(index); }, Qt::QueuedConnection);
}

// The buttons of an issue's row: open what its change edited, revert the change.
QWidget* ChangesView::issue_actions(const wq::Issue& issue, std::optional<std::size_t> blocker) {
    const auto index = issue.change;
    auto* actions = new QWidget;
    auto* go = row_button(QStringLiteral("chevron-right"), tx(Text::ChangesGoToTheObject), actions);
    if (const auto target = change_target(session_.workspace(), session_.workspace().changes()[index])) {
        connect(go, &QToolButton::clicked, this, [this, target = *target] { emit selected(target); });
    } else {
        go->setEnabled(false);
    }
    auto* revert = row_button(QStringLiteral("undo"), tx(Text::ChangesRevertTheChange), actions);
    connect_revert(revert, index, blocker);
    auto* row = new QHBoxLayout(actions);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(2);
    if (issue.unused_media && issue.unused_media->file.kind != wq::FileKind::Media) {
        auto* remove = row_button(QStringLiteral("delete"), tx(Text::ChangesRemoveUnusedMedia), actions);
        row->addWidget(remove);
        connect(
            remove, &QToolButton::clicked, this,
            [this, copy = *issue.unused_media] {
                const auto title = tx(Text::ChangesRemoveUnusedMedia);
                const auto question = tx(Text::ChangesRemoveUnusedMediaQuestion)
                                          .arg(copy.id)
                                          .arg(qs(session_.workspace().location_name(copy)));
                if (QMessageBox::question(this, title, question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
                    QMessageBox::Yes) {
                    if (const auto error = session_.remove_unused_media(copy)) {
                        QMessageBox::warning(this, title, *error);
                    }
                }
            },
            Qt::QueuedConnection);
    }
    row->addWidget(go);
    row->addWidget(revert);
    return actions;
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
    const auto blockers = session_.workspace().revert_blockers();
    fill_changes(blockers);
    fill_issues(blockers);
    fill_outputs();
}

void ChangesView::fill_changes(std::span<const std::optional<std::size_t>> blockers) {
    const auto& workspace = session_.workspace();
    const auto& changes = workspace.changes();
    changes_->setUpdatesEnabled(false);
    changes_->clear();
    const auto files = workspace.changed_files();
    std::map<std::pair<wq::FileKind, std::size_t>, std::vector<std::size_t>> by_file;
    std::map<std::size_t, std::vector<std::size_t>> added_by_package;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        by_file[{changes[i].file.kind, changes[i].file.index}].push_back(i);
        if (changes[i].added_media && changes[i].added_media->file.kind == wq::FileKind::Package) {
            added_by_package[changes[i].added_media->file.index].push_back(i);
        }
    }
    summary_->setText(changes.empty() ? tx(Text::ChangesNoChangesDropAWemOn)
                                      : tx(Text::ChangesChangesInFileS).arg(changes.size()).arg(files.size()));
    for (const auto& file : files) {
        auto* group = new QTreeWidgetItem(changes_);
        int count = 0;
        if (const auto it = by_file.find({file.kind, file.index}); it != by_file.end()) {
            for (const std::size_t i : it->second) {
                ++count;
                auto* item = new QTreeWidgetItem(group);
                item->setText(0, change_text(workspace, changes[i]));
                item->setToolTip(0, qs(changes[i].source));
                item->setData(0, kChangeRole, QVariant::fromValue(i));
                auto* revert =
                    localized(new QPushButton(icons::get(QStringLiteral("undo")), QString()), Text::ChangesRevert);
                connect_revert(revert, i, blockers[i]);
                changes_->setItemWidget(item, 1, revert);
            }
        }
        bool home_banks = false;  // banks opened from the package, not copies
        if (file.kind == wq::FileKind::Package) {
            if (const auto it = added_by_package.find(file.index); it != added_by_package.end()) {
                count += add_new_media(group, it->second);
            }
            home_banks = add_packed_copies(group, file);
        }
        group->setText(0, count > 0    ? tx(Text::ChangesChanges).arg(qs(workspace.file_name(file))).arg(count)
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
    changes_->setUpdatesEnabled(true);
}

// .wem that new sounds of a bank stream from the package; reverted with them.
int ChangesView::add_new_media(QTreeWidgetItem* group, std::span<const std::size_t> indices) {
    const auto& workspace = session_.workspace();
    const auto& changes = workspace.changes();
    int count = 0;
    for (const std::size_t i : indices) {
        const auto& change = changes[i];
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

void ChangesView::fill_issues(std::span<const std::optional<std::size_t>> blockers) {
    const auto& workspace = session_.workspace();
    issues_->setUpdatesEnabled(false);
    issues_->clear();
    // Skip scanning unopened banks/packages on disk during interactive UI refreshes;
    // export_mod() still runs the full check(true).
    const auto issues = workspace.changes().empty() ? std::vector<wq::Issue>{} : workspace.check(false);
    for (const auto& issue : issues) {
        const QString text = issue_text(workspace, issue);
        auto* item = new QTreeWidgetItem(issues_);
        item->setText(0, QStringLiteral("⚠  ") + text);
        item->setToolTip(0, text);
        item->setForeground(0, wq::is_error(issue.kind) ? colors::error() : colors::modified());
        item->setData(0, kChangeRole, QVariant::fromValue(issue.change));
        issues_->setItemWidget(item, 1, issue_actions(issue, blockers[issue.change]));
    }
    issues_->setUpdatesEnabled(true);
    checks_->setVisible(!issues.empty());
    fit_rows(issues_, kIssueRows);
}

void ChangesView::fill_outputs() {
    const auto& workspace = session_.workspace();
    const auto settings = export_options();
    const auto files = workspace.saved_files(settings);
    const auto mode = workspace.header_mode(settings);
    const bool show_header = workspace.has_xorpad() || workspace.has_encrypted_bank() || bank_header_choice_.has_value();
    header_row_->setVisible(show_header);
    {
        const QSignalBlocker block_header(bank_header_);
        if (const int index = bank_header_->findData(static_cast<int>(mode)); index >= 0) {
            bank_header_->setCurrentIndex(index);
        }
    }
    if (show_header && mode == wq::HeaderMode::Encrypt && !workspace.has_xorpad()) {
        header_warning_->setText(QStringLiteral("⚠  ") + tx(Text::ChangesBankHeaderEncryptNeedsKey));
        header_warning_->setStyleSheet(QStringLiteral("color: %1").arg(colors::error().name()));
        header_warning_->show();
    } else if (show_header && mode == wq::HeaderMode::Encrypt && workspace.xorpad_recovered()) {
        header_warning_->setText(QStringLiteral("⚠  ") + tx(Text::ChangesBankHeaderRecoveredWarning));
        header_warning_->setStyleSheet(QStringLiteral("color: %1").arg(colors::modified().name()));
        header_warning_->show();
    } else {
        header_warning_->hide();
    }

    const bool mod_folder = settings.target == wq::SaveTarget::ModFolder;
    const bool no_folder = mod_folder && settings.folder.empty();
    QString where_text = !mod_folder ? tx(Text::ChangesOverTheOriginals)
                         : no_folder ? tx(Text::ChangesExportSettings)
                                     : tx(Text::ChangesSaveTo).arg(qs(settings.folder.filename()));
    if (show_header && !no_folder) {
        if (mode == wq::HeaderMode::Encrypt) {
            where_text += tx(Text::ChangesBankHeaderEncryptBadge);
        } else if (mode == wq::HeaderMode::Plain) {
            where_text += tx(Text::ChangesBankHeaderPlainBadge);
        }
    }
    where_->setText(where_text.replace(QLatin1Char('&'), QStringLiteral("&&")));
    QString where_tip = tx(Text::ChangesExportSettings);
    if (mod_folder) {
        where_tip +=
            QLatin1Char('\n') + (no_folder ? tx(Text::ChangesNoModFolderSelected)
                                           : QDir::toNativeSeparators(qs(settings.folder)));
    }
    if (show_header) {
        where_tip += QStringLiteral("\n%1: %2").arg(tx(Text::ChangesBankHeaders), bank_header_->currentText());
    }
    where_->setToolTip(where_tip);
    QString export_tip;
    if (!files.empty()) {
        if (no_folder) {
            export_tip = tx(Text::ChangesSelectTheModFolder);
        } else {
            QStringList lines;
            for (const auto& file : files) {
                // Zero-width spaces let the tooltip wrap long paths at separators.
                lines << QDir::toNativeSeparators(qs(workspace.output_path(file, settings)))
                             .replace(QLatin1Char('\\'), QStringLiteral("\\​"));
            }
            export_tip = tx(Text::ChangesToBeWritten).arg(lines.join(QLatin1Char('\n')));
        }
    }
    export_->setToolTip(export_tip);
    export_->setText(files.empty() ? tx(Text::ChangesExport) : tx(Text::ChangesExportFiles).arg(files.size()));
    export_->setEnabled(!files.empty());
}

bool ChangesView::export_mod() {
    const auto& workspace = session_.workspace();
    const auto options = export_options();
    if (workspace.header_mode(options) == wq::HeaderMode::Encrypt && !workspace.has_xorpad()) {
        QMessageBox::warning(this, tx(Text::ChangesExporting), tx(Text::ChangesBankHeaderEncryptNeedsKey));
        return false;
    }
    if (workspace.saved_files(options).empty()) {
        return false;
    }
    if (!in_place() && folder_->text().trimmed().isEmpty()) {
        where_->setChecked(true);
        choose_folder();
        if (folder_->text().trimmed().isEmpty()) {
            return false;
        }
    }
    const bool has_errors =
        std::ranges::any_of(workspace.check(), [](const wq::Issue& issue) { return wq::is_error(issue.kind); });
    if (has_errors && QMessageBox::question(this, tx(Text::ChangesExporting), tx(Text::ChangesSomeChangesBreakFiles)) !=
                          QMessageBox::Yes) {
        return false;
    }
    if (in_place() && QMessageBox::question(this, tx(Text::ChangesExporting),
                                            tx(Text::ChangesWriteOverTheOriginalsACopy)) != QMessageBox::Yes) {
        return false;
    }
    const auto report = session_.save(export_options());
    if (!report.errors.empty()) {
        QStringList errors;
        for (const auto& error : report.errors) {
            errors << qs(error);
        }
        QMessageBox::warning(this, tx(Text::ChangesExporting), errors.join(QLatin1Char('\n')));
        return false;
    }
    session_.log(wwiser::LogLevel::Info, tx(Text::ChangesFilesExported).arg(report.written.size()));
    return true;
}

}  // namespace wq::gui
