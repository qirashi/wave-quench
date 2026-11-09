#include "replace_folder_dialog.h"

#include "blocks.h"
#include "qt_text.h"
#include "title_bar.h"

#include <QCheckBox>
#include <QCoreApplication>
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

namespace wwgui {
namespace {

const QString kEveryWemKey = QStringLiteral("replace/everyWem");
constexpr int kIdsShown = 6;

QString tr(const char* text) {
    return QCoreApplication::translate("ReplaceFolderDialog", text);
}

QString wem_list(std::span<const std::int64_t> ids) {
    QStringList shown;
    for (std::size_t i = 0; i < ids.size() && i < kIdsShown; ++i) {
        shown << QStringLiteral("%1.wem").arg(ids[i]);
    }
    if (ids.size() > kIdsShown) {
        shown << tr("ещё %1").arg(ids.size() - kIdsShown);
    }
    return shown.join(QStringLiteral(", "));
}

QString target_text(const wwtools::FileMatch& match) {
    switch (match.kind) {
        case wwtools::MatchKind::Id: return tr("%1.wem · по ID").arg(match.id);
        case wwtools::MatchKind::Event: return tr("%1.wem · событие %2").arg(match.id).arg(qs(match.name));
        case wwtools::MatchKind::Object: return tr("%1.wem · звук %2").arg(match.id).arg(qs(match.name));
    }
    return {};
}

QString miss_text(const wwtools::FileMiss& miss) {
    switch (miss.reason) {
        case wwtools::MissReason::UnknownId: return tr("такого ID нет ни в одном банке и пакете");
        case wwtools::MissReason::NotLoaded:
            return tr("%1его .wem не открыт: откройте его .pck или .wem")
                .arg(miss.name.empty() ? QString() : qs(miss.name) + QStringLiteral(": "));
        case wwtools::MissReason::UnknownName: return tr("в имени нет ID, а события или звука с таким именем нет");
        case wwtools::MissReason::SeveralMedia:
            return tr("%1 играет %2 .wem: %3").arg(qs(miss.name)).arg(miss.candidates.size()).arg(wem_list(miss.candidates));
        case wwtools::MissReason::SeveralFiles:
            return tr("на %1 есть и другой файл").arg(wem_list(miss.candidates));
    }
    return {};
}

// Where the copies of a .wem are: "music.bnk (начало), music.pck".
struct Copies {
    QString text;
    bool prefetch = false;  // a bank keeps only the start
    bool streamed = false;  // a whole copy is open too
};

Copies copies_of(const wwtools::Workspace& workspace, std::int64_t id) {
    Copies copies;
    QStringList names;
    for (const auto& copy : workspace.locate_media(id)) {
        names << qs(workspace.location_name(copy)) + (copy.prefetch ? tr(" (начало)") : QString());
        copies.prefetch = copies.prefetch || copy.prefetch;
        copies.streamed = copies.streamed || copy.file.kind != wwtools::FileKind::Bank;
    }
    copies.text = names.join(QStringLiteral(", "));
    return copies;
}

bool is_music(const wwtools::Workspace& workspace, std::int64_t id) {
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
    ReplaceFolderDialog(QWidget* parent, const wwtools::Workspace& workspace, const QString& folder,
                        std::span<const std::filesystem::path> files)
        : QDialog(parent), workspace_(workspace), folder_(to_path(folder)), files_(files.begin(), files.end()) {
        setWindowTitle(tr("Заменить звуки из папки"));

        auto* where = new QLabel(QDir::toNativeSeparators(folder), this);
        where->setObjectName(QStringLiteral("sectionTitle"));
        where->setWordWrap(true);
        auto* rules = new QLabel(tr("Файл находит свой .wem по имени: «123456.wav» и «любое имя [123456].wav» — по ID, "
                                    "«Имя события.wav» и «Имя звука.wav» — по имени. Звук не .wem кодируется как "
                                    "оригинал."),
                                 this);
        rules->setObjectName(QStringLiteral("muted"));
        rules->setWordWrap(true);

        tree_ = new QTreeWidget(this);
        tree_->setColumnCount(3);
        tree_->setHeaderLabels({tr("Файл"), tr("Что заменит"), tr("Копии или причина")});
        tree_->setRootIsDecorated(true);
        tree_->setUniformRowHeights(true);
        tree_->header()->setStretchLastSection(true);

        every_wem_ = new QCheckBox(tr("Если у события или звука несколько .wem — заменить все"), this);
        every_wem_->setToolTip(tr("Например, варианты случайного контейнера: все станут этим звуком"));
        every_wem_->setChecked(settings().value(kEveryWemKey, false).toBool());

        notes_ = new QLabel(this);
        notes_->setObjectName(QStringLiteral("muted"));
        notes_->setWordWrap(true);

        buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
        buttons_->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("primaryButton"));
        buttons_->button(QDialogButtonBox::Cancel)->setText(tr("Отмена"));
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
        outer->addWidget(installTitleBar(this));
        outer->addLayout(content, 1);
        resize(900, 620);

        rebuild();
    }

    const std::vector<wwtools::FileMatch>& matches() const noexcept { return plan_.matches; }

private:
    QString relative(const std::filesystem::path& file) const {
        return QDir::toNativeSeparators(qs(file.lexically_relative(folder_)));
    }

    void rebuild() {
        plan_ = wwtools::match_files(workspace_, files_, every_wem_->isChecked());
        tree_->clear();
        add_matches();
        add_misses(wwtools::MissReason::SeveralMedia, tr("Несколько .wem: %1"));
        add_misses(wwtools::MissReason::SeveralFiles, tr("Несколько файлов на один .wem: %1"));
        add_unmatched();
        tree_->resizeColumnToContents(0);
        tree_->setColumnWidth(0, std::min(tree_->columnWidth(0), 360));
        tree_->resizeColumnToContents(1);
        tree_->setColumnWidth(1, std::min(tree_->columnWidth(1), 300));

        auto* ok = buttons_->button(QDialogButtonBox::Ok);
        ok->setText(tr("Заменить (%1)").arg(plan_.matches.size()));
        ok->setEnabled(!plan_.matches.empty());
    }

    void add_matches() {
        if (plan_.matches.empty()) {
            notes_->setText(tr("Ни один файл не нашёл свой .wem в открытых файлах."));
            return;
        }
        std::size_t prefetch = 0;
        std::size_t without_stream = 0;
        std::size_t music = 0;
        auto* top = group(tree_, tr("Заменятся: %1"), plan_.matches.size());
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
        if (prefetch > 0) {
            notes << tr("У %1 .wem банк хранит только начало (prefetch): в банке оно заменится началом нового "
                        "звука той же длины, весь звук — в копии из .pck.")
                         .arg(prefetch);
        }
        if (without_stream > 0) {
            notes << tr("Для %1 из них .pck не открыт: в игре прозвучит только начало. Откройте пакет.")
                         .arg(without_stream);
        }
        if (music > 0) {
            notes << tr("%1 .wem — музыка: длина клипов и сегментов в банке обновится по новым звукам.").arg(music);
        }
        notes_->setText(notes.join(QLatin1Char('\n')));
    }

    void add_misses(wwtools::MissReason reason, const QString& title) {
        std::vector<const wwtools::FileMiss*> misses;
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
        std::vector<const wwtools::FileMiss*> misses;
        for (const auto& miss : plan_.misses) {
            if (miss.reason == wwtools::MissReason::UnknownId || miss.reason == wwtools::MissReason::NotLoaded ||
                miss.reason == wwtools::MissReason::UnknownName) {
                misses.push_back(&miss);
            }
        }
        if (misses.empty()) {
            return;
        }
        auto* top = group(tree_, tr("Без пары: %1"), misses.size());
        for (const auto* miss : misses) {
            auto* item = new QTreeWidgetItem(top, {relative(miss->file), QString(), miss_text(*miss)});
            item->setToolTip(2, miss_text(*miss));
        }
        top->setExpanded(true);
    }

    const wwtools::Workspace& workspace_;
    std::filesystem::path folder_;
    std::vector<std::filesystem::path> files_;
    wwtools::MatchPlan plan_;
    QTreeWidget* tree_ = nullptr;
    QCheckBox* every_wem_ = nullptr;
    QLabel* notes_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
};

}  // namespace

std::optional<std::vector<wwtools::FileMatch>> confirm_folder_replacement(
    QWidget* parent, const wwtools::Workspace& workspace, const QString& folder,
    std::span<const std::filesystem::path> files) {
    ReplaceFolderDialog dialog(parent, workspace, folder, files);
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    return dialog.matches();
}

}  // namespace wwgui
