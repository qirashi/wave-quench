#include "version_compare_dialog.h"
#include "gui_text.h"
#include "qt_text.h"
#include "core/version_compare.h"
#include "audio/player.h"
#include "audio/decoder.h"
#include "icons/icons.h"
#include "name_base_store.h"
#include <QSettings>
#include <QEventLoop>
#include <QPointer>
#include <QStackedLayout>

#include <QDialog>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QLabel>
#include <QComboBox>
#include <QTabBar>
#include <QTreeWidget>
#include <QHeaderView>
#include <QFutureWatcher>
#include <QTimer>
#include <QProgressBar>
#include <QMessageBox>
#include <QStringList>
#include <QBrush>
#include <QColor>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QToolButton>
#include <QTreeWidgetItemIterator>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QCheckBox>
#include <QStyledItemDelegate>
#include <QPainter>
#include <QtConcurrentRun>
#include <memory>
#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <tuple>
#include <iterator>

namespace wq::gui {
namespace {
class CompareDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        auto opt = option;
        const auto background = index.data(Qt::BackgroundRole);
        const auto foreground = index.data(Qt::ForegroundRole);
        if (background.isValid() && (opt.state & QStyle::State_Selected)) {
            opt.palette.setBrush(QPalette::Highlight, background.value<QBrush>());
            opt.palette.setBrush(QPalette::HighlightedText, foreground.value<QBrush>());
            QStyledItemDelegate::paint(painter, opt, index);
            painter->save();
            painter->setPen(opt.palette.color(QPalette::Text));
            painter->drawLine(opt.rect.topLeft(), opt.rect.topRight());
            painter->drawLine(opt.rect.bottomLeft(), opt.rect.bottomRight());
            painter->restore();
            return;
        }
        QStyledItemDelegate::paint(painter, opt, index);
    }
};
QString marker(CompareChange change) {
    switch (change) {
        case CompareChange::Added: return QStringLiteral("+ ");
        case CompareChange::Removed: return QStringLiteral("- ");
        case CompareChange::Modified: return QStringLiteral("~ ");
        default: return {};
    }
}
QString category(CompareKind kind) {
    switch (kind) {
        case CompareKind::Bank: return tx(Text::CompareBanks);
        case CompareKind::Package: return tx(Text::ComparePackages);
        case CompareKind::Event: return tx(Text::CompareEvents);
        case CompareKind::Object: return tx(Text::CompareObjects);
        case CompareKind::Media: return tx(Text::CompareMedia);
    }
    return {};
}
QString state(CompareChange change) {
    switch (change) {
        case CompareChange::Added: return tx(Text::CompareAdded);
        case CompareChange::Removed: return tx(Text::CompareRemoved);
        case CompareChange::Modified: return tx(Text::CompareModified);
        case CompareChange::Unchanged: return {};
    }
    return {};
}

}

void show_version_compare(QWidget* parent) {
    static QPointer<QDialog> opened;
    if (opened) {
        opened->showNormal();
        opened->raise();
        opened->activateWindow();
        return;
    }
    QDialog dialog(parent, Qt::Window);
    dialog.setObjectName(QStringLiteral("versionCompareDialog"));
    opened = &dialog;
    dialog.setWindowModality(Qt::NonModal);
    dialog.setWindowFlag(Qt::WindowMinMaxButtonsHint, true);
    dialog.setWindowTitle(tx(Text::CompareTitle));
    dialog.resize(940, 650);
    auto* layout = new QVBoxLayout(&dialog);
    auto* paths = new QWidget(&dialog);
    auto* form = new QHBoxLayout(paths);
    form->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(paths);
    const auto folder = [&](Text label) {
        auto* row = new QWidget(&dialog);
        auto* line = new QLineEdit(row);
        auto* browse = localized(new QPushButton(row), Text::CompareBrowse);
        auto* h = new QHBoxLayout(row);
        h->setContentsMargins(0, 0, 0, 0);
        h->addWidget(line, 1);
        h->addWidget(browse);
        form->addWidget(new QLabel(tx(label), paths));
        form->addWidget(row, 1);
        QObject::connect(browse, &QPushButton::clicked, &dialog, [&, line, label] {
            const auto path = QFileDialog::getExistingDirectory(&dialog, tx(label), line->text());
            if (!path.isEmpty()) line->setText(path);
        });
        return row;
    };
    auto* old_row = folder(Text::CompareOld);
    auto* new_row = folder(Text::CompareNew);
    auto* old_path = old_row->findChild<QLineEdit*>();
    auto* new_path = new_row->findChild<QLineEdit*>();
    for (auto* line : {old_path, new_path}) {
        const auto key = line == old_path ? QStringLiteral("versionCompare/oldPath") : QStringLiteral("versionCompare/newPath");
        line->setText(QSettings().value(key).toString());
        QObject::connect(line, &QLineEdit::textChanged, &dialog, [key](const QString& value) {
            QSettings().setValue(key, value);
        });
    }
    auto* actions = new QHBoxLayout;
    auto* start = localized(new QPushButton(&dialog), Text::CompareStart);
    actions->addWidget(start, 1);

    layout->addLayout(actions);
    auto* progress_row = new QWidget(&dialog);
    auto* progress_layout = new QStackedLayout(progress_row);
    progress_layout->setContentsMargins(0, 0, 0, 0);
    progress_layout->setStackingMode(QStackedLayout::StackAll);
    auto* progress = new QProgressBar(progress_row);
    progress->setTextVisible(false);
    progress->setFormat(QString());
    auto* percent = new QLabel(progress_row);
    percent->setAlignment(Qt::AlignCenter);
    percent->setAttribute(Qt::WA_TransparentForMouseEvents);
    progress_layout->addWidget(progress);
    progress_layout->addWidget(percent);
    progress_layout->setCurrentWidget(percent);
    layout->addWidget(progress_row);
    auto* summary = new QLabel(&dialog);
    layout->addWidget(summary);
    auto* tabs = new QTabBar(&dialog);
    tabs->setDrawBase(false);
    tabs->setExpanding(false);
    for (auto label : {Text::CompareAll, Text::CompareBanks, Text::ComparePackages, Text::CompareEvents,
                       Text::CompareObjects, Text::CompareMedia}) tabs->addTab(tx(label));
    tabs->addTab(tx(Text::CompareHierarchy));
    layout->addWidget(tabs);
    auto* filters = new QHBoxLayout;
    auto* search = new QLineEdit(&dialog);
    localized(search, Text::CompareSearch, &QLineEdit::setPlaceholderText);
    auto* filter = new QComboBox(&dialog);
    for (auto label : {Text::CompareAll, Text::CompareAdded, Text::CompareRemoved, Text::CompareModified})
        filter->addItem(tx(label));
    filter->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    filter->setMinimumWidth(filter->sizeHint().width() + 24);
    auto* changed_only = localized(new QCheckBox(&dialog), Text::ExplorerChangedFiles);
    auto* auto_fields = localized(new QCheckBox(&dialog), Text::CompareAutoFields);
    filters->addWidget(auto_fields);
    changed_only->hide();
    filters->addWidget(search, 1);
    filters->addWidget(filter);
    filters->addWidget(changed_only);
    auto* expand = new QToolButton(&dialog);
    auto* collapse = new QToolButton(&dialog);
    expand->setIcon(icons::get(QStringLiteral("chevron-down")));
    collapse->setIcon(icons::get(QStringLiteral("chevron-up")));
    localized(expand, Text::ButtonsExpandAllRows, &QWidget::setToolTip);
    localized(collapse, Text::ButtonsCollapseAllRows, &QWidget::setToolTip);
    for (auto* button : {expand, collapse}) {
        button->setAutoRaise(true);
        button->setCursor(Qt::PointingHandCursor);
        filters->addWidget(button);
        button->hide();
    }
    layout->addLayout(filters);
    auto* tree = new QTreeWidget(&dialog);
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    bind_ui_text(tree, [tree] {
        tree->setHeaderLabels({tx(Text::CompareState), tx(Text::CompareType), QStringLiteral("ID"),
                               tx(Text::CompareFile), tx(Text::CompareLanguage), tx(Text::CompareSizeOld),
                               tx(Text::CompareSizeNew)});
    });
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(QHeaderView::Interactive);
    tree->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    auto* vertical = new QSplitter(Qt::Vertical, &dialog);
    auto* results = new QWidget(vertical);
    auto* results_layout = new QVBoxLayout(results);
    results_layout->setContentsMargins(0, 0, 0, 0);
    results_layout->addWidget(tree, 1);
    tree->setItemDelegate(new CompareDelegate(tree));
    auto* hierarchy = new QSplitter(Qt::Horizontal, &dialog);
    auto* old_tree = new QTreeWidget(hierarchy);
    auto* new_tree = new QTreeWidget(hierarchy);
    bind_ui_text(old_tree, [old_tree] {
        old_tree->setHeaderLabels({tx(Text::CompareOld), QStringLiteral("ID"), tx(Text::CompareState)});
    });
    bind_ui_text(new_tree, [new_tree] {
        new_tree->setHeaderLabels({tx(Text::CompareNew), QStringLiteral("ID"), tx(Text::CompareState)});
    });
    for (auto* view : {old_tree, new_tree}) {
        view->setUniformRowHeights(true);
        view->setItemDelegate(new CompareDelegate(view));
        view->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    }
    results_layout->addWidget(hierarchy, 1);
    hierarchy->hide();
    auto* details = new QSplitter(Qt::Vertical, &dialog);
    auto* field_button = localized(new QPushButton(details), Text::CompareFields);
    details->addWidget(field_button);
    auto* playback = new QWidget(details);
    auto* playback_layout = new QHBoxLayout(playback);
    playback_layout->setContentsMargins(0, 0, 0, 0);
    auto* play_old = localized(new QPushButton(playback), Text::CompareOld);
    auto* play_new = localized(new QPushButton(playback), Text::CompareNew);
    auto* play_stop = localized(new QPushButton(playback), Text::CommonStop);
    for (auto* button : {play_old, play_new, play_stop}) playback_layout->addWidget(button);
    details->addWidget(playback);
    playback->hide();
    auto* fields = new QTreeWidget(details);
    bind_ui_text(fields, [fields] {
        fields->setHeaderLabels({tx(Text::CommonName), tx(Text::CompareOld), tx(Text::CompareNew)});
    });
    fields->setUniformRowHeights(true);
    fields->setItemDelegate(new CompareDelegate(fields));
    fields->header()->setSectionResizeMode(QHeaderView::Interactive);
    fields->setColumnWidth(0, 300);
    details->addWidget(fields);
    fields->hide();
    vertical->addWidget(results);
    vertical->addWidget(details);
    vertical->setStretchFactor(0, 1);
    vertical->setStretchFactor(1, 0);
    vertical->setSizes({500, 120});
    layout->addWidget(vertical, 1);
    details->hide();
    VersionComparison result;
    std::shared_ptr<CompareProgress> job;
    QFutureWatcher<VersionComparison> watcher;
    QTimer timer;
    timer.setInterval(200);
    bool hierarchy_ready = false;
    bool syncing = false;
    std::filesystem::path compared_old, compared_new;
    VersionChange selected_change{};
    audio::Player player;
    const auto play = [&](bool previous) {
        try {
            player.stop();
            auto bytes = comparison_media(previous ? compared_old : compared_new, selected_change);
            player.play(std::make_unique<audio::Decoder>(std::move(bytes), selected_change.id + ".wem"));
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, tx(Text::PlaybackCouldntPlay), qs(e.what()));
        }
    };
    QObject::connect(play_old, &QPushButton::clicked, &dialog, [&] { play(true); });
    QObject::connect(play_new, &QPushButton::clicked, &dialog, [&] { play(false); });
    QObject::connect(play_stop, &QPushButton::clicked, &dialog, [&] { player.stop(); });
    QFutureWatcher<std::vector<CompareField>> field_watcher;
    std::size_t selection_revision = 0, field_revision = 0;
    const auto request_fields = [&] {
        if (field_watcher.isRunning()) return;
        field_revision = selection_revision;
        field_button->setEnabled(false);
        field_watcher.setFuture(QtConcurrent::run([old = compared_old, current = compared_new, change = selected_change] {
            return compare_fields(old, current, change);
        }));
    };
    QObject::connect(field_button, &QPushButton::clicked, &dialog, request_fields);
    QObject::connect(&field_watcher, &QFutureWatcher<std::vector<CompareField>>::finished, &dialog, [&] {
        field_button->setEnabled(true);
        if (field_revision != selection_revision || details->isHidden()) {
            if (auto_fields->isChecked() && details->isVisible() && field_button->isVisible()) request_fields();
            return;
        }
        try {
            const auto rows = field_watcher.result();
            fields->clear();
            const auto append = [&](auto&& self, QTreeWidgetItem* parent_item, const CompareField& row) -> void {
                auto* item = parent_item ? new QTreeWidgetItem(parent_item) : new QTreeWidgetItem(fields);
                item->setText(0, marker(row.change) + qs(row.name));
                item->setText(1, qs(row.old_value));
                item->setText(2, qs(row.new_value));
                if (row.change != CompareChange::Unchanged) {
                    const QColor color(row.change == CompareChange::Added ? "#286040" :
                        row.change == CompareChange::Removed ? "#803838" : "#806020");
                    const bool branch_only = !row.children.empty() && row.old_value == row.new_value &&
                                             row.change == CompareChange::Modified;
                    item->setForeground(0, QBrush(color.lighter(160)));
                    if (branch_only) {
                        auto font = item->font(0);
                        font.setBold(true);
                        item->setFont(0, font);
                    } else {
                        for (int col = 1; col < 3; ++col) {
                            item->setBackground(col, QBrush(color));
                            item->setForeground(col, QBrush(Qt::white));
                        }
                    }
                }
                for (const auto& child : row.children) self(self, item, child);
                if (row.change != CompareChange::Unchanged && !row.children.empty()) item->setExpanded(true);
            };
            for (const auto& row : rows) append(append, nullptr, row);
            fields->show();
            vertical->setSizes({vertical->height() / 2, vertical->height() / 2});
        } catch (const std::exception& e) {
            QMessageBox::warning(&dialog, tx(Text::CompareError), qs(e.what()));
        } catch (...) {
            QMessageBox::warning(&dialog, tx(Text::CompareError), tx(Text::CompareError));
        }
    });
    const auto show_details = [&](const VersionChange& change) {
        ++selection_revision;
        selected_change = change;
        player.stop();
        const bool media = change.kind == CompareKind::Media && change.name == "WEM";
        playback->setVisible(media);
        play_old->setEnabled(change.change != CompareChange::Added);
        play_new->setEnabled(change.change != CompareChange::Removed);
        fields->clear();
        fields->hide();
        field_button->setVisible(change.kind == CompareKind::Bank || change.kind == CompareKind::Object ||
                                 change.kind == CompareKind::Event);
        const bool hidden = details->isHidden();
        details->setVisible(media || field_button->isVisibleTo(details));
        if (auto_fields->isChecked() && field_button->isVisible()) request_fields();
        if (hidden) vertical->setSizes({qMax(100, vertical->height() - 36), 36});
    };
    QObject::connect(auto_fields, &QCheckBox::toggled, &dialog, [&](bool enabled) {
        if (enabled && details->isVisible() && field_button->isVisible()) request_fields();
    });
    using SyncKey = std::tuple<std::string, std::string, std::string, std::string>;
    std::map<SyncKey, QTreeWidgetItem*> old_nodes, new_nodes;
    const auto sync_key = [](QTreeWidgetItem* item) -> SyncKey {
        return {item->data(0, Qt::UserRole).toString().toStdString(),
                item->data(0, Qt::UserRole + 1).toString().toStdString(),
                item->data(0, Qt::UserRole + 2).toString().toStdString(),
                item->data(0, Qt::UserRole + 3).toString().toStdString()};
    };
    const auto paint_change = [](QTreeWidgetItem* item, CompareChange change, bool phantom = false) {
        if (change == CompareChange::Unchanged) return;
        const auto base = item->treeWidget()->palette().color(QPalette::Base);
        const bool dark = base.lightness() < 128;
        const QColor accent(change == CompareChange::Added ? (dark ? "#79b98b" : "#236b38") :
            change == CompareChange::Removed ? (dark ? "#d87e7e" : "#a32e2e") :
            (dark ? "#c8a05b" : "#886016"));
        const double mix = phantom ? 0.18 : 0.32;
        const QColor background(
            static_cast<int>(base.red() * (1 - mix) + accent.red() * mix),
            static_cast<int>(base.green() * (1 - mix) + accent.green() * mix),
            static_cast<int>(base.blue() * (1 - mix) + accent.blue() * mix));
        for (int col = 0; col < item->treeWidget()->columnCount(); ++col) {
            item->setBackground(col, QBrush(background));
            item->setForeground(col, QBrush(accent));
            auto font = item->font(col);
            font.setItalic(phantom);
            item->setFont(col, font);
        }
    };
    const auto fill_hierarchy = [&](QTreeWidget* view, bool previous) {
        const QSignalBlocker blocker(view);
        view->setUpdatesEnabled(false);
        view->clear();
        using Key = SyncKey;
        auto& nodes = previous ? old_nodes : new_nodes;
        nodes.clear();
        std::map<std::pair<std::string, std::string>, QTreeWidgetItem*> banks;
        std::map<QString, QTreeWidgetItem*> folders;
        const auto folder_for = [&](const QString& path) {
            QTreeWidgetItem* parent_item = nullptr;
            QString prefix;
            bool inside_package = false;
            const auto parts = path.split(QLatin1Char('/'));
            for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
                prefix += parts[i] + QLatin1Char('/');
                const bool package = !inside_package && parts[i].endsWith(QStringLiteral(".pck"), Qt::CaseInsensitive);
                auto& folder_item = folders[prefix];
                if (!folder_item) {
                    folder_item = parent_item ? new QTreeWidgetItem(parent_item) : new QTreeWidgetItem(view);
                    folder_item->setText(0, parts[i]);
                    folder_item->setIcon(0, icons::get(package ? QStringLiteral("package") :
                        inside_package ? QStringLiteral("symbol-namespace") : QStringLiteral("folder")));
                    folder_item->setData(0, Qt::UserRole + 8, !inside_package && !package);
                    folder_item->setData(0, Qt::UserRole, prefix);
                    folder_item->setData(0, Qt::UserRole + 4, static_cast<int>(CompareChange::Unchanged));
                    nodes.try_emplace(Key{prefix.toStdString(), "", "", ""}, folder_item);
                }
                parent_item = folder_item;
                inside_package |= package;
            }
            return parent_item;
        };
        std::map<std::pair<std::string, std::string>, std::pair<bool, bool>> presence;
        std::map<std::string, const VersionChange*> bank_changes;
        std::map<QTreeWidgetItem*, QTreeWidgetItem*> parents;
        for (const auto& c : result.hierarchy) {
            if (c.kind == CompareKind::Bank) continue;
            auto& sides = presence[{c.file, c.language}];
            sides.first |= c.change != CompareChange::Added;
            sides.second |= c.change != CompareChange::Removed;
        }
        for (const auto& c : result.hierarchy) {
            if (c.kind != CompareKind::Bank) continue;
            bank_changes.emplace(c.file, &c);
            auto it = presence.lower_bound({c.file, ""});
            if (it == presence.end() || it->first.first != c.file)
                presence[{c.file, c.language}] = {c.change != CompareChange::Added, c.change != CompareChange::Removed};
            else for (; it != presence.end() && it->first.first == c.file; ++it)
                it->second = {c.change != CompareChange::Added, c.change != CompareChange::Removed};
        }
        for (const auto& c : result.hierarchy) {
            if (c.kind == CompareKind::Bank && !presence.contains({c.file, c.language})) continue;
            const bool phantom = previous ? c.change == CompareChange::Added : c.change == CompareChange::Removed;
            auto& bank = banks[{c.file, c.language}];
            if (!bank) {
                const auto sides = presence.at({c.file, c.language});
                const bool missing = previous ? !sides.first : !sides.second;
                const auto record = bank_changes.find(c.file);
                const auto change = record != bank_changes.end() ? record->second->change :
                    !sides.first ? CompareChange::Added : !sides.second ? CompareChange::Removed : CompareChange::Unchanged;
                auto* folder_item = folder_for(qs(c.file));
                bank = folder_item ? new QTreeWidgetItem(folder_item) : new QTreeWidgetItem(view);
                bank->setText(0, missing ? QString() : marker(change) + qs(c.file).section(QLatin1Char('/'), -1));
                bank->setText(1, missing ? QString() : qs(c.language));
                bank->setText(2, missing ? QString() : state(change));
                bank->setToolTip(0, qs(c.file));
                bank->setData(0, Qt::UserRole, qs(c.file));
                bank->setData(0, Qt::UserRole + 1, qs(c.language));
                nodes.try_emplace(Key{c.file, c.language, "", ""}, bank);
                bank->setData(0, Qt::UserRole + 4, static_cast<int>(change));
                paint_change(bank, change, missing);
            }
            if (c.kind == CompareKind::Bank) continue;
            const auto& resolved = previous ? c.old_name : c.new_name;
            const auto label = resolved.empty() ? qs(c.name) : qs(c.name) + QStringLiteral(" — ") + qs(resolved);
            auto* item = new QTreeWidgetItem(bank, {phantom ? QString() : marker(c.change) + label,
                phantom ? QString() : qs(c.id), phantom ? QString() : state(c.change)});
            item->setData(0, Qt::UserRole, qs(c.file));
            item->setData(0, Qt::UserRole + 1, qs(c.language));
            item->setData(0, Qt::UserRole + 2, qs(c.id));
            nodes.try_emplace(Key{c.file, c.language, c.id, c.name}, item);
            item->setData(0, Qt::UserRole + 3, qs(c.name));
            item->setData(0, Qt::UserRole + 4, static_cast<int>(c.change));
            item->setData(0, Qt::UserRole + 6, qs(c.old_name + "\n" + c.new_name));
            item->setData(0, Qt::UserRole + 7, static_cast<qulonglong>(&c - result.hierarchy.data()));
            item->setToolTip(0, qs(c.old_links + "\n" + c.new_links +
                (c.moved_from.empty() ? "" : "\n" + c.moved_from + " -> " + c.moved_to)));
            paint_change(item, c.change, phantom);
        }
        const auto resolve = [&](const VersionChange& c, const std::string& id) {
            auto it = nodes.lower_bound(Key{c.file, c.language, id, ""});
            if (it == nodes.end() || std::get<0>(it->first) != c.file ||
                std::get<1>(it->first) != c.language || std::get<2>(it->first) != id) return nodes.end();
            const auto next = std::next(it);
            if (next != nodes.end() && std::get<0>(next->first) == c.file &&
                std::get<1>(next->first) == c.language && std::get<2>(next->first) == id) return nodes.end();
            return it;
        };
        for (const auto& c : result.hierarchy) {
            if (c.kind == CompareKind::Bank) continue;
            const auto it = nodes.find(Key{c.file, c.language, c.id, c.name});
            if (it == nodes.end()) continue;
            // Both views use the same display topology, preferring the new parent.
            const auto lines = qs(c.change == CompareChange::Removed ? c.old_links : c.new_links).split(QLatin1Char('\n'));
            for (const auto& line : lines) {
                if (!line.startsWith(QStringLiteral("Parent: "))) continue;
                const auto p = resolve(c, line.mid(8).toStdString());
                if (p != nodes.end() && p->second != it->second) parents[it->second] = p->second;
                break;
            }
            for (const auto& line : lines) {
                if (!line.startsWith(QStringLiteral("Child: "))) continue;
                const auto child = resolve(c, line.mid(7).toStdString());
                if (child != nodes.end() && child->second != it->second)
                    parents.try_emplace(child->second, it->second);
            }
        }
        for (const auto& c : result.hierarchy) {
            if (c.kind == CompareKind::Bank) continue;
            const auto it = nodes.find(Key{c.file, c.language, c.id, c.name});
            if (it == nodes.end()) continue;
            auto* item = it->second;
            const auto relation = parents.find(item);
            if (relation == parents.end()) continue;
            auto* parent = relation->second;
            std::set<QTreeWidgetItem*> seen{item};
            auto* cursor = parent;
            while (cursor && seen.insert(cursor).second) {
                const auto next = parents.find(cursor);
                cursor = next == parents.end() ? nullptr : next->second;
            }
            if (cursor) continue;
            item->parent()->removeChild(item);
            parent->addChild(item);
        }
        // Stable partition preserves the common order within each group.
        std::vector<QTreeWidgetItem*> branches;
        for (QTreeWidgetItemIterator it(view); *it; ++it)
            if ((*it)->childCount()) branches.push_back(*it);
        for (auto* item : branches) {
            auto children = item->takeChildren();
            std::stable_partition(children.begin(), children.end(),
                                  [](const QTreeWidgetItem* child) { return child->childCount() != 0; });
            item->addChildren(children);
        }
        const auto sort_folders = [&](QTreeWidgetItem* parent_item) {
            auto children = parent_item->takeChildren();
            std::stable_partition(children.begin(), children.end(), [](const QTreeWidgetItem* child) {
                return child->data(0, Qt::UserRole + 8).toBool();
            });
            parent_item->addChildren(children);
        };
        sort_folders(view->invisibleRootItem());
        for (const auto& [path, folder_item] : folders) sort_folders(folder_item);
        std::vector<QTreeWidgetItem*> rows;
        for (QTreeWidgetItemIterator it(view); *it; ++it) rows.push_back(*it);
        for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
            auto* item = *it;
            bool changed = item->data(0, Qt::UserRole + 4).toInt() != static_cast<int>(CompareChange::Unchanged);
            for (int i = 0; i < item->childCount(); ++i)
                changed |= item->child(i)->data(0, Qt::UserRole + 5).toBool();
            item->setData(0, Qt::UserRole + 5, changed);
            int count = item->data(0, Qt::UserRole + 4).toInt() != static_cast<int>(CompareChange::Unchanged) ? 1 : 0;
            for (int i = 0; i < item->childCount(); ++i)
                count += item->child(i)->data(0, Qt::UserRole + 9).toInt();
            item->setData(0, Qt::UserRole + 9, count);
            if (count && item->childCount() && !item->text(0).isEmpty())
                item->setText(0, item->text(0) + QStringLiteral(" [%1]").arg(count));
            if (changed && item->data(0, Qt::UserRole + 4).toInt() == static_cast<int>(CompareChange::Unchanged))
                paint_change(item, CompareChange::Modified, true);
        }
        view->setUpdatesEnabled(true);
    };
    for (auto* view : {old_tree, new_tree}) {
        auto* other = view == old_tree ? new_tree : old_tree;
        const auto counterpart = [&, other](QTreeWidgetItem* item) -> QTreeWidgetItem* {
            if (!item) return nullptr;
            const auto& nodes = other == old_tree ? old_nodes : new_nodes;
            const auto it = nodes.find(sync_key(item));
            return it == nodes.end() ? nullptr : it->second;
        };
        QObject::connect(view, &QTreeWidget::itemExpanded, &dialog, [&, counterpart](QTreeWidgetItem* item) {
            if (!syncing) if (auto* match = counterpart(item)) match->setExpanded(true);
        });
        QObject::connect(view, &QTreeWidget::itemCollapsed, &dialog, [&, counterpart](QTreeWidgetItem* item) {
            if (!syncing) if (auto* match = counterpart(item)) match->setExpanded(false);
        });
        QObject::connect(view, &QTreeWidget::currentItemChanged, &dialog, [&, other, counterpart](QTreeWidgetItem* item) {
            if (syncing) return;
            syncing = true;
            auto* match = counterpart(item);
            other->setCurrentItem(match);
            if (match && !match->isHidden()) other->scrollToItem(match);
            if (item && item->data(0, Qt::UserRole + 7).isValid()) {
                const auto index = item->data(0, Qt::UserRole + 7).toULongLong();
                if (index < result.hierarchy.size()) show_details(result.hierarchy[index]);
            } else if (item && !item->data(0, Qt::UserRole).toString().endsWith(QLatin1Char('/'))) {
                const auto file = item->data(0, Qt::UserRole).toString().toStdString();
                const auto found = std::find_if(result.changes.begin(), result.changes.end(), [&](const auto& row) {
                    return row.kind == CompareKind::Bank && row.file == file;
                });
                if (found != result.changes.end()) show_details(*found);
                else {
                    VersionChange bank{};
                    bank.kind = CompareKind::Bank;
                    bank.change = CompareChange::Unchanged;
                    bank.file = file;
                    show_details(bank);
                }
            } else details->hide();
            syncing = false;
        });
        QObject::connect(view->verticalScrollBar(), &QScrollBar::valueChanged, &dialog, [&, view, other](int value) {
            if (syncing) return;
            syncing = true;
            other->verticalScrollBar()->setValue(value);
            syncing = false;
        });
    }
    QObject::connect(expand, &QToolButton::clicked, &dialog, [&] {
        syncing = true;
        old_tree->expandAll();
        new_tree->expandAll();
        syncing = false;
    });
    QObject::connect(collapse, &QToolButton::clicked, &dialog, [&] {
        syncing = true;
        old_tree->collapseAll();
        new_tree->collapseAll();
        syncing = false;
    });
    const auto filter_hierarchy = [&](QTreeWidget* view) {
        const auto query = search->text().trimmed();
        std::vector<QTreeWidgetItem*> items;
        for (QTreeWidgetItemIterator it(view); *it; ++it) items.push_back(*it);
        for (auto it = items.rbegin(); it != items.rend(); ++it) {
            auto* item = *it;
            const bool matches = query.isEmpty() ||
                item->data(0, Qt::UserRole + 6).toString().contains(query, Qt::CaseInsensitive) ||
                item->data(0, Qt::UserRole + 1).toString().contains(query, Qt::CaseInsensitive) ||
                item->data(0, Qt::UserRole + 2).toString().contains(query, Qt::CaseInsensitive) ||
                item->data(0, Qt::UserRole + 3).toString().contains(query, Qt::CaseInsensitive) ||
                item->data(0, Qt::UserRole).toString().contains(query, Qt::CaseInsensitive);
            bool visible = matches && (!filter->currentIndex() ||
                item->data(0, Qt::UserRole + 4).toInt() == filter->currentIndex() - 1);
            if (changed_only->isChecked() && !item->data(0, Qt::UserRole + 5).toBool()) visible = false;
            for (int i = 0; i < item->childCount(); ++i)
                if (!item->child(i)->isHidden()) visible = true;
            item->setHidden(!visible);
            if (visible && (!query.isEmpty() || filter->currentIndex()) && item->childCount()) item->setExpanded(true);
        }
    };
    const auto populate = [&] {
        const bool hierarchy_mode = tabs->currentIndex() == 6;
        tree->setVisible(!hierarchy_mode);
        hierarchy->setVisible(hierarchy_mode);
        expand->setVisible(hierarchy_mode);
        collapse->setVisible(hierarchy_mode);
        changed_only->setVisible(hierarchy_mode);
        filter->setEnabled(true);
        if (hierarchy_mode) {
            details->hide();
            syncing = true;
            if (!hierarchy_ready) {
                fill_hierarchy(old_tree, true);
                fill_hierarchy(new_tree, false);
                hierarchy_ready = true;
            }
            filter_hierarchy(old_tree);
            filter_hierarchy(new_tree);
            syncing = false;
            return;
        }
        tree->setUpdatesEnabled(false);
        tree->clear();
        const auto query = search->text();
        for (const auto& change : result.changes) {
            if (tabs->currentIndex() && tabs->currentIndex() != static_cast<int>(change.kind) + 1) continue;
            if (filter->currentIndex() && filter->currentIndex() != static_cast<int>(change.change) + 1) continue;
            const auto file = qs(change.file), name = qs(change.name), id = qs(change.id);
            const auto resolved = qs(change.new_name.empty() ? change.old_name : change.new_name);
            if (!query.isEmpty() && !file.contains(query, Qt::CaseInsensitive) &&
                !name.contains(query, Qt::CaseInsensitive) && !id.contains(query, Qt::CaseInsensitive) &&
                !qs(change.old_name).contains(query, Qt::CaseInsensitive) && !qs(change.new_name).contains(query, Qt::CaseInsensitive)) continue;
            const auto type = name.isEmpty() ? category(change.kind) : name;
            auto* item = new QTreeWidgetItem(tree, {marker(change.change) + state(change.change), resolved.isEmpty() ? type : type + QStringLiteral(" — ") + resolved,
                id, file, qs(change.language), QString::number(change.old_size), QString::number(change.new_size)});
            item->setToolTip(3, file);
            item->setData(0, Qt::UserRole, static_cast<qulonglong>(&change - result.changes.data()));
            paint_change(item, change.change);
        }
        tree->setUpdatesEnabled(true);
    };
    QObject::connect(tree, &QTreeWidget::currentItemChanged, &dialog, [&](QTreeWidgetItem* item) {
        details->hide();
        if (!item) return;
        const auto index = item->data(0, Qt::UserRole).toULongLong();
        if (index >= result.changes.size()) return;
        const auto& change = result.changes[index];
        show_details(change);
    });
    const auto running = [&](bool active) {
        old_row->setEnabled(!active);
        new_row->setEnabled(!active);
        start->setEnabled(true);
        start->setText(tx(active ? Text::FnvStop : Text::CompareStart));
        progress_row->setVisible(active);
    };
    running(false);
    QObject::connect(tabs, &QTabBar::currentChanged, &dialog, populate);
    QObject::connect(filter, &QComboBox::currentIndexChanged, &dialog, populate);
    QObject::connect(changed_only, &QCheckBox::toggled, &dialog, populate);
    QObject::connect(search, &QLineEdit::textChanged, &dialog, populate);
    QObject::connect(&timer, &QTimer::timeout, &dialog, [&] {
        const auto total = job->total.load(), done = job->done.load();
        progress->setRange(0, total ? 1000 : 0);
        if (total) progress->setValue(static_cast<int>(1000.0 * done / total));
        percent->setText(total ? QStringLiteral("%1%").arg(static_cast<qulonglong>(100 * done / total)) : QString());
        summary->setText(tx(Text::CompareProgress).arg(static_cast<qulonglong>(done)).arg(static_cast<qulonglong>(total)));
    });
    QObject::connect(start, &QPushButton::clicked, &dialog, [&] {
        if (watcher.isRunning()) { if (job) job->stop = true; return; }
        player.stop();
        if (old_path->text().isEmpty() || new_path->text().isEmpty()) return;
        ++selection_revision;
        details->hide();
        compared_old = to_path(old_path->text());
        compared_new = to_path(new_path->text());
        result = {};
        tree->clear();
        syncing = true;
        old_nodes.clear();
        new_nodes.clear();
        old_tree->clear();
        new_tree->clear();
        syncing = false;
        hierarchy_ready = false;
        job = std::make_shared<CompareProgress>();
        running(true);
        progress->setRange(0, 0);
        percent->clear();
        timer.start();
        watcher.setFuture(QtConcurrent::run([job = job, old = to_path(old_path->text()), current = to_path(new_path->text()), bases = enabled_base_files()] {
            return compare_versions(old, current, *job, bases);
        }));
    });
    QObject::connect(&watcher, &QFutureWatcher<VersionComparison>::finished, &dialog, [&] {
        timer.stop();
        try {
            result = watcher.result();
            hierarchy_ready = false;
            if (job->stop) summary->setText(tx(Text::CompareCancelled));
            else {
                std::array<int, 3> counts{};
                for (const auto& change : result.changes) ++counts[static_cast<int>(change.change)];
                summary->setText(QStringLiteral("%1: %2   ·   %3: %4   ·   %5: %6")
                    .arg(tx(Text::CompareAdded)).arg(counts[0]).arg(tx(Text::CompareRemoved)).arg(counts[1])
                    .arg(tx(Text::CompareModified)).arg(counts[2]));
                populate();
            }
        } catch (const std::exception& e) {
            summary->setText(tx(Text::CompareError));
            QMessageBox::warning(&dialog, tx(Text::CompareError), qs(e.what()));
        } catch (...) {
            summary->setText(tx(Text::CompareError));
        }
        running(false);
    });
    QEventLoop loop;
    QObject::connect(&dialog, &QDialog::finished, &loop, &QEventLoop::quit);
    if (parent) QObject::connect(parent, &QObject::destroyed, &dialog, &QDialog::reject);
    dialog.show();
    loop.exec();
    if (job) job->stop = true;
    try {
        field_watcher.waitForFinished();
    } catch (...) {
        // Closing discards the field comparison.
    }
    try {
        watcher.waitForFinished();
    } catch (...) {
        // Closing the window discards the result, including worker errors.
    }
}
}

