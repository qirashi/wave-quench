#include "core/workspace.h"

#include "core/media.h"

#include <wwiser/errors.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <format>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace wq {
namespace {

using wwiser::LogLevel;
using wwiser::path_to_utf8;


bool listed(std::span<const FileRef> files, FileRef file) {
    return std::ranges::find(files, file) != files.end();
}

// A change that is in one of `files` or puts a .wem there.
bool touches(const Change& change, std::span<const FileRef> files) {
    return listed(files, change.file) || (change.kind == ChangeKind::Media && listed(files, change.location.file)) ||
           (change.added_media && listed(files, change.added_media->file));
}

// The index of every file once `files` are closed; nothing for those.
struct FileIndices {
    std::vector<std::optional<std::size_t>> banks;
    std::vector<std::optional<std::size_t>> packages;
    std::vector<std::optional<std::size_t>> media;

    const std::vector<std::optional<std::size_t>>& of(FileKind kind) const {
        switch (kind) {
            case FileKind::Bank: return banks;
            case FileKind::Package: return packages;
            case FileKind::Media: return media;
        }
        throw wwiser::Error("unknown file kind");
    }

    // Throws if the file is closed.
    FileRef moved(FileRef file) const { return {file.kind, of(file.kind).at(file.index).value()}; }
};

std::vector<std::optional<std::size_t>> kept_indices(FileKind kind, std::size_t count,
                                                     std::span<const FileRef> closed) {
    std::vector<std::optional<std::size_t>> indices(count);
    std::size_t next = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!listed(closed, {kind, i})) {
            indices[i] = next++;
        }
    }
    return indices;
}

template <typename T>
std::vector<T> kept_items(std::vector<T> items, const std::vector<std::optional<std::size_t>>& indices) {
    std::vector<T> kept;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (indices[i]) {
            kept.push_back(std::move(items[i]));
        }
    }
    return kept;
}

}  // namespace

NameCoverage name_coverage(std::span<const wwiser::Root* const> banks, wwiser::Names& names) {
    NameCoverage coverage;
    std::unordered_set<std::int64_t> seen_events;
    for (const auto* bank : banks) {
        for (const auto* item : wwiser::hirc_items(*bank)) {
            const auto* field = wwiser::Hierarchy::id_field(*item);
            const auto id = field ? wwiser::as_int(field->value()) : std::nullopt;
            if (!id) {
                continue;
            }
            ++coverage.total;
            const auto* row = names.find(*id, field->hash_type());
            const bool hashname = row && row->hashname && field->hash_type() != wwiser::HashType::None;
            const bool is_named = row && (hashname || row->guidname);
            if (is_named) {
                ++coverage.named;
            }
            if (wwiser::Hierarchy::is_event(*item) && seen_events.insert(*id).second) {
                ++coverage.events_total;
                if (is_named) {
                    ++coverage.events_named;
                }
            }
        }
    }
    return coverage;
}

Workspace::Workspace(wwiser::Logger logger) : logger_(std::move(logger)) {
    history_.set_live_changes(&changes_);
    reindex();
}

Workspace::BatchReindex::BatchReindex(Workspace& workspace) noexcept : workspace_(workspace) {
    ++workspace_.reindex_defer_;
}

Workspace::BatchReindex::~BatchReindex() {
    if (--workspace_.reindex_defer_ == 0 && workspace_.reindex_pending_) {
        workspace_.reindex();
    }
}

void Workspace::request_reindex() {
    if (reindex_defer_ > 0) {
        reindex_pending_ = true;
    } else {
        reindex();
    }
}

void Workspace::log(LogLevel level, std::string_view message) const {
    if (logger_) {
        logger_(level, message);
    }
}

std::unordered_set<std::string> Workspace::open_files() const {
    std::unordered_set<std::string> keys;
    for (const auto& file : files()) {
        keys.insert(file_key(file));
    }
    return keys;
}

std::vector<std::size_t> Workspace::add(LoadBatch batch) {
    auto open = open_files();
    const auto skip = [this, &open](const InputFile& input) {
        if (open.insert(file_key(input.file)).second) {
            return false;
        }
        log(LogLevel::Info, std::format("{}: already open", path_to_utf8(input.file.filename())));
        return true;
    };
    std::vector<std::size_t> added;
    for (auto& bank : batch.banks) {
        if (bank.packed) {
            add_home_bank(std::move(bank));
        } else if (!skip(bank.input)) {
            bank.root->set_names(names_);
            added.push_back(banks_.size());
            banks_.push_back({std::move(bank.input), std::move(bank.root)});
        }
    }
    for (auto& package : batch.packages) {
        if (!skip(package.input)) {
            packages_.push_back({std::move(package.input), std::move(package.package)});
        }
    }
    for (auto& media : batch.media) {
        if (!skip(media.input)) {
            media_.push_back({std::move(media.input), media.id, media.size, std::nullopt});
        }
    }
    find_packed_banks();
    reindex();
    return added;
}

// A bank read from a package entry: the entry is its file.
void Workspace::add_home_bank(LoadedBank bank) {
    const PackedSlot slot = *bank.packed;
    const auto id = bank.root->id();
    const bool open = std::ranges::any_of(packed_banks_, [&](const PackedBank& packed) {
        return packed.package == slot.package && packed.language == slot.language &&
               banks_.at(packed.bank).root->id() == id;
    });
    if (open || slot.package >= packages_.size()) {
        log(LogLevel::Info, std::format("{}: already open", path_to_utf8(bank.input.file.filename())));
        return;
    }
    bank.root->set_names(names_);
    packed_banks_.push_back({banks_.size(), slot.package, slot.language});
    banks_.push_back({std::move(bank.input), std::move(bank.root), true});
}

void Workspace::clear() {
    bank_options_.xorpad.reset();
    xorpad_recovered_ = false;
    changes_.clear();
    history_.clear();
    hierarchy_.reset();  // points into the banks
    banks_.clear();
    packages_.clear();
    media_.clear();
    packed_banks_.clear();
    names_.reset();
    coverage_ = {};
    unsaved_ = false;
    ++edit_count_;
    reindex();
}

// The files and the banks that live in the packages among them: those go
// with their package.
std::vector<FileRef> Workspace::with_home_banks(std::span<const FileRef> files) const {
    std::vector<FileRef> all(files.begin(), files.end());
    for (const auto& packed : packed_banks_) {
        const FileRef bank{FileKind::Bank, packed.bank};
        if (banks_.at(packed.bank).in_package && listed(files, {FileKind::Package, packed.package}) &&
            !listed(all, bank)) {
            all.push_back(bank);
        }
    }
    return all;
}

bool Workspace::can_close(std::span<const FileRef> files) const {
    const auto closing = with_home_banks(files);
    return !unsaved_ ||
           std::ranges::none_of(changes_, [&closing](const Change& change) { return touches(change, closing); });
}

void Workspace::close(std::span<const FileRef> requested) {
    if (!can_close(requested)) {
        throw wwiser::Error("a file to close has unsaved changes");
    }
    const auto all = with_home_banks(requested);
    const std::span<const FileRef> files = all;
    std::erase_if(changes_, [files](const Change& change) { return touches(change, files); });
    history_.clear();  // its steps name files by their index
    const FileIndices indices{kept_indices(FileKind::Bank, banks_.size(), files),
                              kept_indices(FileKind::Package, packages_.size(), files),
                              kept_indices(FileKind::Media, media_.size(), files)};
    for (auto& change : changes_) {
        change.file = indices.moved(change.file);
        if (change.kind == ChangeKind::Media || change.file.kind == FileKind::Package) {
            change.location.file = indices.moved(change.location.file);
        }
        if (change.added_media) {
            change.added_media->file = indices.moved(change.added_media->file);
        }
    }
    for (auto& packed : packed_banks_) {
        if (!indices.banks.at(packed.bank) && indices.packages.at(packed.package) &&
            !banks_.at(packed.bank).in_package && packed.original_bytes) {
            if (const auto id = banks_.at(packed.bank).root->id()) {
                packages_.at(packed.package)
                    .package->replace(wwiser::PackageTable::Banks, static_cast<std::uint64_t>(*id),
                                      std::move(*packed.original_bytes), packed.language);
            }
        }
    }
    std::erase_if(packed_banks_, [&indices](const PackedBank& packed) {
        return !indices.banks.at(packed.bank) || !indices.packages.at(packed.package);
    });
    for (auto& packed : packed_banks_) {
        packed.bank = *indices.banks[packed.bank];
        packed.package = *indices.packages[packed.package];
    }

    hierarchy_.reset();  // points into the banks
    banks_ = kept_items(std::move(banks_), indices.banks);
    packages_ = kept_items(std::move(packages_), indices.packages);
    media_ = kept_items(std::move(media_), indices.media);
    log(LogLevel::Info, std::format("closed {} files", files.size()));
    if (empty()) {
        clear();
        return;
    }
    if (names_) {
        coverage_ = name_coverage(roots(), *names_);
    }
    reindex();
}

bool Workspace::empty() const noexcept {
    return banks_.empty() && packages_.empty() && media_.empty();
}

void Workspace::set_names(std::shared_ptr<wwiser::Names> names, NameCoverage coverage) {
    names_ = std::move(names);
    coverage_ = coverage;
    for (auto& bank : banks_) {
        bank.root->set_names(names_);
    }
    index_languages();  // a name base may name a language
}

std::vector<const wwiser::Root*> Workspace::roots() const {
    std::vector<const wwiser::Root*> roots;
    for (const auto& bank : banks_) {
        roots.push_back(bank.root.get());
    }
    return roots;
}

std::vector<std::filesystem::path> Workspace::files() const {
    std::vector<std::filesystem::path> files;
    for (const auto& bank : banks_) {
        if (!bank.in_package) {
            files.push_back(bank.input.file);
        }
    }
    for (const auto& package : packages_) {
        files.push_back(package.input.file);
    }
    for (const auto& media : media_) {
        files.push_back(media.input.file);
    }
    return files;
}

const InputFile& Workspace::input(FileRef file) const {
    switch (file.kind) {
        case FileKind::Bank: return banks_.at(file.index).input;
        case FileKind::Package: return packages_.at(file.index).input;
        case FileKind::Media: break;
    }
    return media_.at(file.index).input;
}

std::string Workspace::file_name(FileRef file) const {
    return path_to_utf8(input(file).file.filename());
}

// A bank switched for another since the last reindex() (undo of a structure
// change) isn't in bank_indices_ yet and is looked for one by one.
std::optional<std::size_t> Workspace::bank_index(const wwiser::Root& root) const {
    if (const auto found = bank_indices_.find(&root);
        found != bank_indices_.end() && found->second < banks_.size() && banks_[found->second].root.get() == &root) {
        return found->second;
    }
    for (std::size_t i = 0; i < banks_.size(); ++i) {
        if (banks_[i].root.get() == &root) {
            return i;
        }
    }
    return std::nullopt;
}

void Workspace::reindex() {
    reindex_pending_ = false;
    bank_indices_.clear();
    for (std::size_t i = 0; i < banks_.size(); ++i) {
        bank_indices_.emplace(banks_[i].root.get(), i);
    }
    index_languages();
    index_hierarchy();
    media_index_.clear();
    for (std::size_t i = 0; i < banks_.size(); ++i) {
        for (const auto& location : file_media({FileKind::Bank, i})) {
            media_index_.emplace(location.id, location);
        }
    }
    for (std::size_t i = 0; i < packages_.size(); ++i) {
        for (const auto& location : file_media({FileKind::Package, i})) {
            media_index_.emplace(location.id, location);
        }
    }
    for (std::size_t i = 0; i < media_.size(); ++i) {
        for (const auto& location : file_media({FileKind::Media, i})) {
            media_index_.emplace(location.id, location);
        }
    }
}

std::unordered_set<std::uint32_t> Workspace::media_ids() const {
    std::unordered_set<std::uint32_t> ids;
    for (const auto& entry : media_index_) {
        ids.insert(static_cast<std::uint32_t>(entry.first));
    }
    for (const auto& entry : media_owners_) {
        ids.insert(static_cast<std::uint32_t>(entry.first));
    }
    return ids;
}

// What depends on the order of the banks (hierarchy_roots()): the copy of an
// object linked and the order of the owners of a .wem.
void Workspace::index_hierarchy() {
    hierarchy_banks_ = hierarchy_roots();
    hierarchy_ = std::make_unique<wwiser::Hierarchy>(hierarchy_banks_);
    media_owners_.clear();
    for (const auto* object : hierarchy_->objects()) {
        for (const auto id : referenced_media(*object)) {
            media_owners_.emplace(id, object);
        }
    }
}

}  // namespace wq
