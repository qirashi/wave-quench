#include "replace_folder_dialog.h"

#include "blocks.h"
#include "gui_text.h"
#include "layout_memory.h"
#include "qt_text.h"
#include "title_bar.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QStringList>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace wq::gui {
namespace {

const QString kEveryWemKey = QStringLiteral("replace/everyWem");
constexpr int kIdsShown = 6;

QString wem_list(std::span<const std::int64_t> ids) {
    QStringList shown;
    for (std::size_t i = 0; i < ids.size() && i < kIdsShown; ++i) {
        shown << QStringLiteral("%1.wem").arg(ids[i]);
    }
    if (ids.size() > kIdsShown) {
        shown << tx(Text::ReplaceFolderMore).arg(ids.size() - kIdsShown);
    }
    return shown.join(QStringLiteral(", "));
}

QString target_text(const wq::FileMatch& match) {
    switch (match.kind) {
        case wq::MatchKind::Id: return tx(Text::ReplaceFolderWemByID).arg(match.id);
        case wq::MatchKind::Event: return tx(Text::ReplaceFolderWemEvent).arg(match.id).arg(qs(match.name));
        case wq::MatchKind::Object: return tx(Text::ReplaceFolderWemSound).arg(match.id).arg(qs(match.name));
        case wq::MatchKind::Source: return tx(Text::ReplaceFolderWemSource).arg(match.id).arg(qs(match.name));
    }
    return {};
}

QString miss_text(const wq::FileMiss& miss) {
    switch (miss.reason) {
        case wq::MissReason::UnknownId: return tx(Text::ReplaceFolderNoBankOrPackageHasThis);
        case wq::MissReason::NotLoaded:
            return tx(Text::ReplaceFolderItsWemIsNotOpenOpen)
                .arg(miss.name.empty() ? QString() : qs(miss.name) + QStringLiteral(": "));
        case wq::MissReason::UnknownName: return tx(Text::ReplaceFolderTheNameHasNoIDAnd);
        case wq::MissReason::SeveralMedia:
            return tx(Text::ReplaceFolderPlaysWem)
                .arg(qs(miss.name))
                .arg(miss.candidates.size())
                .arg(wem_list(miss.candidates));
        case wq::MissReason::SeveralFiles:
            return tx(Text::ReplaceFolderAnotherFileIsAlsoFor).arg(wem_list(miss.candidates));
    }
    return {};
}

// Where the copies of a .wem are: "music.bnk (начало), music.pck".
struct Copies {
    QString text;
    bool prefetch = false;  // a bank keeps only the start
    bool streamed = false;  // a whole copy is open too
};

Copies copies_of(const wq::Workspace& workspace, std::int64_t id) {
    Copies copies;
    QStringList names;
    for (const auto& copy : workspace.copies_to_replace(id)) {
        names << qs(workspace.location_name(copy)) + (copy.prefetch ? tx(Text::ReplaceFolderStartOnly) : QString());
        copies.prefetch = copies.prefetch || copy.prefetch;
        copies.streamed = copies.streamed || copy.file.kind != wq::FileKind::Bank;
    }
    copies.text = names.join(QStringLiteral(", "));
    return copies;
}

bool is_music(const wq::Workspace& workspace, std::int64_t id) {
    const auto owners = workspace.media_owners(id);
    return std::ranges::any_of(owners, [](const wwiser::Object* owner) { return owner->name() == "CAkMusicTrack"; });
}

QTreeWidgetItem* group(QTreeWidget* tree, const QString& title, std::size_t count) {
    auto* item = new QTreeWidgetItem(tree, {title.arg(count)});
    QFont font = item->font(0);
    font.setBold(true);
    item->setFont(0, font);
    item->setFirstColumnSpanned(true);
    return item;
}

class ReplaceFolderDialog : public QDialog {
public:
    ReplaceFolderDialog(QWidget* parent, const wq::Workspace& workspace, const QString& folder,
                        std::span<const std::filesystem::path> files)
        : QDialog(parent), workspace_(workspace), folder_(to_path(folder)), files_(files.begin(), files.end()) {
        setWindowTitle(tx(Text::CommonBatchReplace));

        auto* where = new QLabel(QDir::toNativeSeparators(folder), this);
        where->setObjectName(QStringLiteral("sectionTitle"));
        where->setWordWrap(true);
        auto* rules = localized(new QLabel(this), Text::ReplaceFolderAFileFindsItsWemBy);
        rules->setObjectName(QStringLiteral("muted"));
        rules->setWordWrap(true);

        tree_ = new QTreeWidget(this);
        tree_->setColumnCount(3);
        bind_ui_text(tree_, [this] {
            tree_->setHeaderLabels(
                {tx(Text::CommonFile), tx(Text::ReplaceFolderReplaces), tx(Text::ReplaceFolderCopiesOrReason)});
        });
        tree_->setRootIsDecorated(true);
        tree_->setUniformRowHeights(true);
        tree_->header()->setStretchLastSection(true);

        every_wem_ = localized(new QCheckBox(this), Text::ReplaceFolderIfAnEventOrSoundHas);
        localized(every_wem_, Text::ReplaceFolderForExampleTheVariantsOfA, &QWidget::setToolTip);
        every_wem_->setChecked(settings().value(kEveryWemKey, false).toBool());

        notes_ = new QLabel(this);
        notes_->setObjectName(QStringLiteral("muted"));
        notes_->setWordWrap(true);

        buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons_->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("primaryButton"));
        buttons_->button(QDialogButtonBox::Cancel)->setText(tx(Text::CommonCancel));
        connect(buttons_, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(every_wem_, &QCheckBox::toggled, this, [this](bool on) {
            settings().setValue(kEveryWemKey, on);
            rebuild();
        });

        auto* content = new QVBoxLayout;
        content->setContentsMargins(12, 10, 12, 12);
        content->setSpacing(10);
        content->addWidget(where);
        content->addWidget(rules);
        content->addWidget(list_block(tree_, this), 1);
        content->addWidget(every_wem_);
        content->addWidget(notes_);
        content->addWidget(buttons_);
        auto* outer = new QVBoxLayout(this);
        outer->setContentsMargins(0, 0, 0, 0);
        outer->setSpacing(0);
        outer->addWidget(install_title_bar(this));
        outer->addLayout(content, 1);
        resize(900, 620);
        remember_geometry(this, QStringLiteral("batch-replace"));

        rebuild();
    }

    const std::vector<wq::FileMatch>& matches() const noexcept { return plan_.matches; }

private:
    QString relative(const std::filesystem::path& file) const {
        return QDir::toNativeSeparators(qs(file.lexically_relative(folder_)));
    }

    void rebuild() {
        plan_ = wq::match_files(workspace_, files_, every_wem_->isChecked());
        tree_->clear();
        add_matches();
        add_misses(wq::MissReason::SeveralMedia, tx(Text::ReplaceFolderSeveralWem));
        add_misses(wq::MissReason::SeveralFiles, tx(Text::ReplaceFolderSeveralFilesForOneWem));
        add_unmatched();
        tree_->resizeColumnToContents(0);
        tree_->setColumnWidth(0, std::min(tree_->columnWidth(0), 360));
        tree_->resizeColumnToContents(1);
        tree_->setColumnWidth(1, std::min(tree_->columnWidth(1), 300));

        auto* ok = buttons_->button(QDialogButtonBox::Ok);
        ok->setText(tx(Text::ReplaceFolderReplace).arg(plan_.matches.size()));
        ok->setEnabled(!plan_.matches.empty());
    }

    void add_matches() {
        if (plan_.matches.empty()) {
            notes_->setText(tx(Text::ReplaceFolderNoFileFoundItsWemIn));
            return;
        }
        std::size_t prefetch = 0;
        std::size_t without_stream = 0;
        std::size_t music = 0;
        auto* top = group(tree_, tx(Text::ReplaceFolderToBeReplaced), plan_.matches.size());
        for (const auto& match : plan_.matches) {
            const Copies copies = copies_of(workspace_, match.id);
            auto* item = new QTreeWidgetItem(top, {relative(match.file), target_text(match), copies.text});
            item->setToolTip(2, copies.text);
            prefetch += copies.prefetch ? 1 : 0;
            without_stream += copies.prefetch && !copies.streamed ? 1 : 0;
            music += is_music(workspace_, match.id) ? 1 : 0;
        }
        top->setExpanded(true);

        QStringList notes;
        if (const auto language = workspace_.voice_language()) {
            notes << tx(Text::ReplaceFolderVoiceLanguage).arg(qs(workspace_.voice_language_name(*language)));
        }
        if (prefetch > 0) {
            notes << tx(Text::ReplaceFolderForWemTheBankHoldsOnly).arg(prefetch);
        }
        if (without_stream > 0) {
            notes << tx(Text::ReplaceFolderForOfThemThePckIs).arg(without_stream);
        }
        if (music > 0) {
            notes << tx(Text::ReplaceFolderWemAreMusicTheLengthOf).arg(music);
        }
        notes_->setText(notes.join(QLatin1Char('\n')));
    }

    void add_misses(wq::MissReason reason, const QString& title) {
        std::vector<const wq::FileMiss*> misses;
        for (const auto& miss : plan_.misses) {
            if (miss.reason == reason) {
                misses.push_back(&miss);
            }
        }
        if (misses.empty()) {
            return;
        }
        auto* top = group(tree_, title, misses.size());
        for (const auto* miss : misses) {
            auto* item = new QTreeWidgetItem(top, {relative(miss->file), qs(miss->name), miss_text(*miss)});
            item->setToolTip(2, miss_text(*miss));
        }
        top->setExpanded(true);
    }

    void add_unmatched() {
        std::vector<const wq::FileMiss*> misses;
        for (const auto& miss : plan_.misses) {
            if (miss.reason == wq::MissReason::UnknownId || miss.reason == wq::MissReason::NotLoaded ||
                miss.reason == wq::MissReason::UnknownName) {
                misses.push_back(&miss);
            }
        }
        if (misses.empty()) {
            return;
        }
        auto* top = group(tree_, tx(Text::ReplaceFolderUnmatched), misses.size());
        for (const auto* miss : misses) {
            auto* item = new QTreeWidgetItem(top, {relative(miss->file), QString(), miss_text(*miss)});
            item->setToolTip(2, miss_text(*miss));
        }
        top->setExpanded(true);
    }

    const wq::Workspace& workspace_;
    std::filesystem::path folder_;
    std::vector<std::filesystem::path> files_;
    wq::MatchPlan plan_;
    QTreeWidget* tree_ = nullptr;
    QCheckBox* every_wem_ = nullptr;
    QLabel* notes_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

}  // namespace

std::optional<std::vector<wq::FileMatch>> confirm_folder_replacement(QWidget* parent, const wq::Workspace& workspace,
                                                                     const QString& folder,
                                                                     std::span<const std::filesystem::path> files) {
    ReplaceFolderDialog dialog(parent, workspace, folder, files);
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    return dialog.matches();
}

}  // namespace wq::gui
