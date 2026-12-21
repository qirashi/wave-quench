#include "explorer_model.h"

#include "bank_reparse.h"

#include "gui_text.h"
#include "input_place.h"
#include "qt_text.h"
#include "session.h"
#include "style.h"

#include "core/media.h"

#include <wwiser/hierarchy.h>

#include <QDir>
#include <QFont>

#include <algorithm>
#include <array>
#include <map>
#include <utility>

namespace wq::gui {
namespace {

constexpr std::array kCategories{Category::Events, Category::Sounds, Category::Music, Category::Buses, Category::Other};

constexpr std::array kTables{wwiser::PackageTable::Sounds, wwiser::PackageTable::Banks,
                             wwiser::PackageTable::Externals};

QString table_title(wwiser::PackageTable table) {
    switch (table) {
        case wwiser::PackageTable::Sounds: return tx(Text::ExplorerWemSounds);
        case wwiser::PackageTable::Banks: return tx(Text::ExplorerBanks);
        case wwiser::PackageTable::Externals: return tx(Text::ExplorerExternalSources);
    }
    return {};
}

// "ambient" of "ambient.bnk" and "ambient.pck", the bank first.
std::pair<QString, int> file_key(const wq::Workspace& workspace, wq::FileRef file) {
    return {qs(workspace.input(file).file.stem()).toLower(), file.kind == wq::FileKind::Bank ? 0 : 1};
}

}  // namespace

ExplorerModel::ExplorerModel(Session& session, QObject* parent)
    : QAbstractItemModel(parent), session_(session), root_(std::make_unique<Item>()) {}

ExplorerModel::~ExplorerModel() = default;

ExplorerModel::Item& ExplorerModel::add(Item& parent, Target target, QString text, QIcon icon, QString count) const {
    auto item = std::make_unique<Item>();
    item->target = std::move(target);
    item->text = std::move(text);
    item->icon = std::move(icon);
    item->count = std::move(count);
    item->parent = &parent;
    item->row = static_cast<int>(parent.children.size());
    parent.children.push_back(std::move(item));
    return *parent.children.back();
}

void ExplorerModel::rebuild() {
    beginResetModel();
    root_ = std::make_unique<Item>();
    add_files(*root_);
    endResetModel();
}

// The opened folders as a tree: their subfolders and files.
struct ExplorerModel::Folder {
    QString title;
    QString path;                                        // the whole path, for the tooltip
    QString place;                                       // "common/ru": the target's title
    std::map<QString, std::unique_ptr<Folder>> folders;  // by the name in lower case
    std::vector<wq::FileRef> files;

    Folder& child(const QString& key, const QString& name, const QString& full) {
        auto& slot = folders[key.toLower()];
        if (!slot) {
            slot = std::make_unique<Folder>();
            slot->title = name;
            slot->path = full;
            slot->place = place.isEmpty() ? name : place + QLatin1Char('/') + name;
        }
        return *slot;
    }

    std::size_t count() const {
        std::size_t total = files.size();
        for (const auto& [key, folder] : folders) {
            total += folder->count();
        }
        return total;
    }
};

namespace {

// The folder of the tree a file goes to; files opened by themselves stay on
// top, the project's folder is the top itself (Session::project_folder).
ExplorerModel::Folder& folder_for(ExplorerModel::Folder& top, const wq::InputFile& input,
                                  const std::filesystem::path& project) {
    if (!input.in_folder) {
        return top;
    }
    const QString base = QDir::toNativeSeparators(qs(input.base));
    const QStringList place = input_place(input);
    ExplorerModel::Folder* folder = input.base == project ? &top : &top.child(base, place.front(), base);
    for (qsizetype i = 1; i < place.size(); ++i) {
        folder = &folder->child(place[i], place[i], folder->path + QDir::separator() + place[i]);
    }
    return *folder;
}

}  // namespace

// The loose .wem on top, from any folder: they are no part of the game's
// sections and are needed often.
void ExplorerModel::add_files(Item& root) {
    const auto& workspace = session_.workspace();
    const auto& project = session_.project_folder();
    Folder top;
    top.path = QDir::toNativeSeparators(qs(project));
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        folder_for(top, workspace.banks()[i].input, project).files.push_back({wq::FileKind::Bank, i});
    }
    for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
        folder_for(top, workspace.packages()[i].input, project).files.push_back({wq::FileKind::Package, i});
    }
    if (!workspace.media_files().empty()) {
        Target target;
        target.kind = Target::Kind::LooseMedia;
        add(root, target, tx(Text::CommonLooseWem), media_icon(), QString::number(workspace.media_files().size()));
    }
    add_folder(root, top);
}

// As in a file manager: the subfolders first, then the files; a package next
// to its bank.
void ExplorerModel::add_folder(Item& item, Folder& folder) {
    for (const auto& [key, sub] : folder.folders) {
        Target target;
        target.kind = Target::Kind::Folder;
        target.title = sub->place;
        Item& child = add(item, target, sub->title + QLatin1Char('/'), folder_icon(), QString::number(sub->count()));
        child.tooltip = sub->path;
        add_folder(child, *sub);
    }
    const auto& workspace = session_.workspace();
    std::ranges::stable_sort(folder.files, [&](const wq::FileRef& a, const wq::FileRef& b) {
        return file_key(workspace, a) < file_key(workspace, b);
    });
    for (const auto file : folder.files) {
        add_file(item, file);
    }
}

void ExplorerModel::add_file(Item& parent, wq::FileRef file) {
    if (file.kind == wq::FileKind::Bank) {
        add_bank(parent, file.index);
    } else {
        add_package(parent, file.index);
    }
}

void ExplorerModel::add_bank(Item& parent, std::size_t index) {
    const auto& workspace = session_.workspace();
    const auto& bank = *workspace.banks()[index].root;
    Target target;
    target.kind = Target::Kind::Bank;
    target.bank = &bank;
    Item& item = add(parent, target, bank_title(bank), bank_icon(), QStringLiteral("v%1").arg(bank.version()));
    if (const auto home = workspace.home_package(index)) {
        const wq::FileRef package{wq::FileKind::Package, *home};
        item.tooltip = QDir::toNativeSeparators(qs(workspace.input(package).file)) +
                       tx(Text::ExplorerOnlyInPackageSavedIntoIt).arg(qs(workspace.file_name(package)));
    } else {
        item.tooltip = QDir::toNativeSeparators(qs(workspace.banks()[index].input.file));
        for (const auto package : workspace.bank_packages(index)) {
            item.tooltip += tx(Text::ExplorerACopyIsInSavedTogether).arg(qs(workspace.file_name(package)));
        }
    }

    std::map<Category, std::size_t> counts;
    for (const auto* object : wwiser::hirc_items(bank)) {
        ++counts[object_category(*object)];
    }
    for (const auto category : kCategories) {
        if (counts[category] == 0) {
            continue;
        }
        Target part = target;
        part.kind = Target::Kind::Category;
        part.category = category;
        Item& group =
            add(item, part, category_title(category), category_icon(category), QString::number(counts[category]));
        group.populated = false;
    }
    const auto media = workspace.file_media({wq::FileKind::Bank, index}).size();
    if (media > 0) {
        Target part = target;
        part.kind = Target::Kind::BankMedia;
        add(item, part, tx(Text::CommonMediaWem), media_icon(), QString::number(media));
    }
    // The link to the packages: what the bank plays from them.
    const auto streamed = wq::streamed_media(bank).size();
    if (streamed > 0) {
        Target part = target;
        part.kind = Target::Kind::BankStreamed;
        add(item, part, tx(Text::CommonStreamedWem), package_icon(), QString::number(streamed));
    }
}

void ExplorerModel::add_package(Item& parent, std::size_t index) {
    const auto& file = session_.workspace().packages()[index];
    Target target;
    target.kind = Target::Kind::Package;
    target.package = index;
    Item& item = add(parent, target, qs(file.input.file.filename()), package_icon(),
                     QStringLiteral("v%1").arg(file.package->version()));
    item.tooltip = QDir::toNativeSeparators(qs(file.input.file));
    for (const auto table : kTables) {
        const auto count = file.package->entries(table).size();
        if (count == 0) {
            continue;
        }
        Target part = target;
        part.kind = Target::Kind::PackageTable;
        part.table = table;
        Item& row = add(item, part, table_title(table),
                        table == wwiser::PackageTable::Banks ? bank_icon() : media_icon(), QString::number(count));
        if (table == wwiser::PackageTable::Banks) {
            row.tooltip = packed_banks_text(index);
        }
    }
}

// "Копия ambient.bnk": the open banks the package holds a copy of.
QString ExplorerModel::packed_banks_text(std::size_t package) const {
    const auto& workspace = session_.workspace();
    QStringList banks;
    for (const auto& entry : workspace.packages()[package].package->entries(wwiser::PackageTable::Banks)) {
        if (const auto bank = workspace.packed_bank(package, entry)) {
            banks << qs(workspace.banks()[*bank].root->filename());
        }
    }
    return banks.isEmpty() ? QString()
                           : tx(Text::ExplorerCopiesOfOpenBanksSavedTogether).arg(banks.join(QStringLiteral(", ")));
}

void ExplorerModel::populate(Item& item) const {
    if (item.populated) {
        return;
    }
    item.populated = true;
    const auto& hierarchy = session_.workspace().hierarchy();
    std::vector<const wwiser::Object*> objects;
    if (item.target.kind == Target::Kind::Category) {
        objects = top_objects(hierarchy, *item.target.bank, item.target.category);
    } else if (item.target.kind == Target::Kind::Object) {
        objects = hierarchy.children(*item.target.object);
    }
    for (const auto* object : objects) {
        Item& child = add(item, Target::of_object(*object), object_title(*object), object_icon(*object));
        child.populated = hierarchy.children(*object).empty();
    }
}

ExplorerModel::Item* ExplorerModel::item(const QModelIndex& index) const {
    return index.isValid() ? static_cast<Item*>(index.internalPointer()) : root_.get();
}

const Target* ExplorerModel::target(const QModelIndex& index) const {
    return index.isValid() ? &item(index)->target : nullptr;
}

QModelIndex ExplorerModel::index_of(const Item& item) const {
    return &item == root_.get() ? QModelIndex() : createIndex(item.row, 0, const_cast<Item*>(&item));
}

ExplorerModel::Item* ExplorerModel::find_file_row(Item& parent, const Target& target) const {
    for (const auto& child : parent.children) {
        if (child->target == target) {
            return child.get();
        }
        const auto kind = child->target.kind;
        if (kind == Target::Kind::Folder || kind == Target::Kind::Bank || kind == Target::Kind::Package) {
            if (auto* found = find_file_row(*child, target)) {
                return found;
            }
        }
    }
    return nullptr;
}

QModelIndex ExplorerModel::index_of(const Target& target) {
    if (target.kind == Target::Kind::Object) {
        return index_of(*target.object);
    }
    const auto* found = find_file_row(*root_, target);
    return found ? index_of(*found) : QModelIndex();
}

QModelIndex ExplorerModel::index_of(const wwiser::Object& object) {
    const auto& hierarchy = session_.workspace().hierarchy();
    // The chain from the top of the category down to the object.
    std::vector<const wwiser::Object*> chain{&object};
    while (!is_top(hierarchy, *chain.back())) {
        chain.push_back(hierarchy.parent(*chain.back()));
    }
    // The category row of the object's bank, in a folder or not.
    Target category;
    category.kind = Target::Kind::Category;
    category.bank = &object.root();
    category.category = object_category(object);
    Item* current = find_file_row(*root_, category);
    if (!current) {
        return {};
    }
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        populate(*current);
        Item* next = nullptr;
        for (auto& child : current->children) {
            if (child->target.object == *it) {
                next = child.get();
                break;
            }
        }
        if (!next) {
            return {};
        }
        current = next;
    }
    return index_of(*current);
}

std::vector<wq::FileRef> ExplorerModel::files(const QModelIndex& index) const {
    std::vector<wq::FileRef> found;
    if (index.isValid()) {
        collect_files(*item(index), found);
    }
    return found;
}

void ExplorerModel::collect_files(const Item& entry, std::vector<wq::FileRef>& files) const {
    const auto& workspace = session_.workspace();
    const auto& target = entry.target;
    switch (target.kind) {
        case Target::Kind::Bank:
            if (const auto index = workspace.bank_index(*target.bank)) {
                files.push_back({wq::FileKind::Bank, *index});
            }
            break;
        case Target::Kind::Package: files.push_back({wq::FileKind::Package, target.package}); break;
        case Target::Kind::LooseMedia:
            for (std::size_t i = 0; i < workspace.media_files().size(); ++i) {
                files.push_back({wq::FileKind::Media, i});
            }
            break;
        case Target::Kind::Folder:
            for (const auto& child : entry.children) {
                collect_files(*child, files);
            }
            break;
        default: break;
    }
}

namespace {

bool is_file_row(Target::Kind kind) {
    return kind == Target::Kind::Folder || kind == Target::Kind::Bank || kind == Target::Kind::Package ||
           kind == Target::Kind::LooseMedia;
}

}  // namespace

bool ExplorerModel::holds_files(const QModelIndex& index) const {
    return index.isValid() && is_file_row(item(index)->target.kind);
}

bool ExplorerModel::in_changed_file(const QModelIndex& index) const {
    const Item* entry = index.isValid() ? item(index) : nullptr;
    while (entry && entry->parent && !is_file_row(entry->target.kind)) {
        entry = entry->parent;
    }
    if (!entry) {
        return false;
    }
    std::vector<wq::FileRef> found;
    collect_files(*entry, found);
    const auto& workspace = session_.workspace();
    return std::ranges::any_of(found, [&](wq::FileRef file) { return workspace.file_changed(file); });
}

bool ExplorerModel::changed(const Item& item) const {
    const auto& workspace = session_.workspace();
    const auto& target = item.target;
    if (target.kind == Target::Kind::Bank) {
        const auto index = workspace.bank_index(*target.bank);
        return index && workspace.file_changed({wq::FileKind::Bank, *index});
    }
    if (target.kind == Target::Kind::Package) {
        return workspace.file_changed({wq::FileKind::Package, target.package});
    }
    return false;
}

void ExplorerModel::rebind(const BankReparse& banks) {
    const auto visit = [&](auto&& self, Item& item) -> void {
        banks.rebind(item.target);
        for (auto& child : item.children) {
            self(self, *child);
        }
    };
    visit(visit, *root_);
}

void ExplorerModel::refresh() {
    refresh_files(*root_);
}

void ExplorerModel::refresh_language() {
    refresh_branch(*root_);
    refresh();
}

void ExplorerModel::refresh_branch(Item& parent) {
    const auto& hierarchy = session_.workspace().hierarchy();
    const auto kind = parent.target.kind;
    if (kind == Target::Kind::Category) {
        std::size_t count = 0;
        for (const auto* object : wwiser::hirc_items(*parent.target.bank)) {
            if (object_category(*object) == parent.target.category) {
                ++count;
            }
        }
        const QString text = QString::number(count);
        if (parent.count != text) {
            parent.count = text;
            const auto count_index = index_of(parent).siblingAtColumn(Count);
            emit dataChanged(count_index, count_index, {Qt::DisplayRole});
        }
    }
    if (kind == Target::Kind::Category || kind == Target::Kind::Object) {
        const auto objects = kind == Target::Kind::Category
                                 ? top_objects(hierarchy, *parent.target.bank, parent.target.category)
                                 : hierarchy.children(*parent.target.object);
        const auto index = index_of(parent);
        if (!parent.populated) {
            if (objects.empty()) {
                parent.populated = true;
                emit dataChanged(index, index);
            }
            return;
        }
        for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
            if (i < static_cast<int>(parent.children.size()) && parent.children[i]->target.object == objects[i]) {
                continue;
            }
            int found = i;
            while (found < static_cast<int>(parent.children.size()) &&
                   parent.children[found]->target.object != objects[i]) {
                ++found;
            }
            if (found < static_cast<int>(parent.children.size())) {
                beginMoveRows(index, found, found, index, i);
                auto child = std::move(parent.children[found]);
                parent.children.erase(parent.children.begin() + found);
                parent.children.insert(parent.children.begin() + i, std::move(child));
                for (int j = i; j <= found; ++j) parent.children[j]->row = j;
                endMoveRows();
            } else {
                beginInsertRows(index, i, i);
                auto& child = add(parent, Target::of_object(*objects[i]), object_title(*objects[i]), object_icon(*objects[i]));
                child.populated = hierarchy.children(*objects[i]).empty();
                auto inserted = std::move(parent.children.back());
                parent.children.pop_back();
                parent.children.insert(parent.children.begin() + i, std::move(inserted));
                for (int j = i; j < static_cast<int>(parent.children.size()); ++j) parent.children[j]->row = j;
                endInsertRows();
            }
        }
        if (parent.children.size() > objects.size()) {
            beginRemoveRows(index, static_cast<int>(objects.size()), static_cast<int>(parent.children.size()) - 1);
            parent.children.resize(objects.size());
            endRemoveRows();
        }
    }
    for (auto& child : parent.children) {
        refresh_branch(*child);
    }
}

// The rows of files, in folders at any depth.
void ExplorerModel::refresh_files(const Item& parent) {
    for (const auto& child : parent.children) {
        const auto kind = child->target.kind;
        if (kind == Target::Kind::Folder) {
            refresh_files(*child);
        } else if (kind == Target::Kind::Bank || kind == Target::Kind::Package) {
            emit dataChanged(index_of(*child), index_of(*child));
        }
    }
}

QModelIndex ExplorerModel::index(int row, int column, const QModelIndex& parent) const {
    if (row < 0 || column < 0 || column >= ColumnCount || parent.column() > 0) {
        return {};
    }
    Item* up = item(parent);
    populate(*up);
    return row < static_cast<int>(up->children.size()) ? createIndex(row, column, up->children[row].get())
                                                       : QModelIndex();
}

QModelIndex ExplorerModel::parent(const QModelIndex& child) const {
    if (!child.isValid()) {
        return {};
    }
    const Item* up = item(child)->parent;
    return up == root_.get() ? QModelIndex() : createIndex(up->row, 0, const_cast<Item*>(up));
}

int ExplorerModel::rowCount(const QModelIndex& parent) const {
    if (parent.column() > 0) {
        return 0;
    }
    Item* up = item(parent);
    populate(*up);
    return static_cast<int>(up->children.size());
}

int ExplorerModel::columnCount(const QModelIndex&) const {
    return ColumnCount;
}

bool ExplorerModel::hasChildren(const QModelIndex& parent) const {
    const Item* up = item(parent);
    return !up->populated || !up->children.empty();
}

QVariant ExplorerModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const Item& entry = *item(index);
    switch (role) {
        case Qt::DisplayRole: return index.column() == Name ? entry.text : entry.count;
        case Qt::DecorationRole: return index.column() == Name ? entry.icon : QVariant();
        case Qt::ForegroundRole:
            if (index.column() == Count) {
                return colors::muted();
            }
            return changed(entry) ? QVariant(colors::modified()) : QVariant();
        case Qt::FontRole:
            if (changed(entry)) {
                QFont font;
                font.setBold(true);
                return font;
            }
            return {};
        case Qt::TextAlignmentRole:
            return index.column() == Count ? QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter) : QVariant();
        case Qt::ToolTipRole:
            if (entry.target.kind == Target::Kind::Object) {
                const auto id = object_id(*entry.target.object);
                return QStringLiteral("%1 · %2").arg(object_kind_text(*entry.target.object),
                                                     id ? id_text(*id) : QString());
            }
            return entry.tooltip.isEmpty() ? QVariant() : QVariant(entry.tooltip);
        case SearchRole: {
            QString text = entry.text;
            if (entry.target.kind == Target::Kind::Object) {
                if (const auto id = object_id(*entry.target.object)) {
                    text += QLatin1Char(' ') + id_text(*id);
                }
            }
            return text;
        }
        default: return {};
    }
}

}  // namespace wq::gui
