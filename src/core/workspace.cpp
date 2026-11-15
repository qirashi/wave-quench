#include "core/workspace.h"

#include "core/files.h"

#include "core/media.h"
#include "core/node_text.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/hierarchy.h>
#include <wwiser/music_length.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>
#include <wwiser/wem.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <exception>
#include <format>
#include <string_view>
#include <tuple>
#include <utility>

namespace wq {
namespace {

using wwiser::LogLevel;
using wwiser::path_to_utf8;

bool same_copy(const MediaLocation& a, const MediaLocation& b) {
    return a.file == b.file && a.id == b.id && a.language == b.language;
}

bool location_less(const MediaLocation& a, const MediaLocation& b) {
    return std::tuple(a.file.kind, a.file.index, a.language) < std::tuple(b.file.kind, b.file.index, b.language);
}

std::optional<wwiser::BankMedia> find_entry(const wwiser::Root& bank, std::int64_t id) {
    for (const auto& entry : wwiser::bank_media(bank)) {
        if (entry.id == id) {
            return entry;
        }
    }
    return std::nullopt;
}

// A name usable as a file name: the characters Windows forbids become "_".
std::string file_safe(std::string name) {
    for (char& c : name) {
        if (std::string_view(R"(<>:"/\|?*)").find(c) != std::string_view::npos ||
            static_cast<unsigned char>(c) < 0x20) {
            c = '_';
        }
    }
    return name;
}

// A path below `base`, or nothing if it isn't there.
std::optional<std::filesystem::path> relative_below(const std::filesystem::path& file,
                                                    const std::filesystem::path& base) {
    const auto relative = file.lexically_relative(base);
    if (relative.empty() || *relative.begin() == "..") {
        return std::nullopt;
    }
    return relative;
}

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
            if (row && (hashname || row->guidname)) {
                ++coverage.named;
            }
        }
    }
    return coverage;
}

Workspace::Workspace(wwiser::Logger logger) : logger_(std::move(logger)) {
    reindex();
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
    changes_.clear();
    hierarchy_.reset();  // points into the banks
    banks_.clear();
    packages_.clear();
    media_.clear();
    packed_banks_.clear();
    names_.reset();
    coverage_ = {};
    unsaved_ = false;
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
    const FileIndices indices{kept_indices(FileKind::Bank, banks_.size(), files),
                              kept_indices(FileKind::Package, packages_.size(), files),
                              kept_indices(FileKind::Media, media_.size(), files)};
    for (auto& change : changes_) {
        change.file = indices.moved(change.file);
        if (change.kind == ChangeKind::Media) {
            change.location.file = indices.moved(change.location.file);
        }
        if (change.added_media) {
            change.added_media->file = indices.moved(change.added_media->file);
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

std::optional<std::size_t> Workspace::bank_index(const wwiser::Root& root) const {
    for (std::size_t i = 0; i < banks_.size(); ++i) {
        if (banks_[i].root.get() == &root) {
            return i;
        }
    }
    return std::nullopt;
}

void Workspace::reindex() {
    hierarchy_ = std::make_unique<wwiser::Hierarchy>(roots());
    media_owners_.clear();
    for (const auto* object : hierarchy_->objects()) {
        for (const auto& source : wwiser::Hierarchy::sources(*object)) {
            media_owners_.emplace(source.source_id, object);
        }
    }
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

// ---------------------------------------------------------------- media

std::vector<MediaLocation> Workspace::file_media(FileRef file) const {
    std::vector<MediaLocation> locations;
    switch (file.kind) {
        case FileKind::Bank: {
            const auto& root = *banks_.at(file.index).root;
            const auto prefetched = prefetched_media(root);
            for (const auto& entry : wwiser::bank_media(root)) {
                locations.push_back({file, entry.id, 0, entry.size, prefetched.contains(entry.id)});
            }
            break;
        }
        case FileKind::Package:
            for (const auto& entry : packages_.at(file.index).package->entries(wwiser::PackageTable::Sounds)) {
                locations.push_back({file, static_cast<std::int64_t>(entry.id), entry.language_id,
                                     static_cast<std::size_t>(entry.size), false});
            }
            break;
        case FileKind::Media: {
            const auto& media = media_.at(file.index);
            const auto size = media.replacement ? media.replacement->size() : media.size;
            locations.push_back({file, media.id, 0, static_cast<std::size_t>(size), false});
            break;
        }
    }
    return locations;
}

std::vector<MediaLocation> Workspace::locate_media(std::int64_t id) const {
    std::vector<MediaLocation> locations;
    const auto [first, last] = media_index_.equal_range(id);
    for (auto it = first; it != last; ++it) {
        locations.push_back(it->second);
    }
    std::ranges::sort(locations, location_less);
    return locations;
}

std::optional<MediaLocation> Workspace::preferred_copy(std::int64_t id) const {
    const auto copies = locate_media(id);
    const auto whole = std::ranges::find_if(copies, [](const MediaLocation& copy) { return !copy.prefetch; });
    if (whole != copies.end()) {
        return *whole;
    }
    return copies.empty() ? std::nullopt : std::optional(copies.front());
}

std::vector<const wwiser::Object*> Workspace::media_owners(std::int64_t id) const {
    std::vector<const wwiser::Object*> owners;
    const auto [first, last] = media_owners_.equal_range(id);
    for (auto it = first; it != last; ++it) {
        if (std::ranges::find(owners, it->second) == owners.end()) {
            owners.push_back(it->second);
        }
    }
    return owners;
}

std::vector<std::uint8_t> Workspace::media_bytes(const MediaLocation& location) const {
    switch (location.file.kind) {
        case FileKind::Bank: {
            const auto& root = *banks_.at(location.file.index).root;
            const auto entry = find_entry(root, location.id);
            if (!entry) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            const auto bytes = wwiser::media_bytes(root, *entry);
            return {bytes.begin(), bytes.end()};
        }
        case FileKind::Package: {
            const auto& package = *packages_.at(location.file.index).package;
            const auto* entry = package.find(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(location.id),
                                             location.language);
            if (!entry) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            return package.bytes(*entry);
        }
        case FileKind::Media: break;
    }
    const auto& media = media_.at(location.file.index);
    return media.replacement ? *media.replacement : read_bytes(media.input.file);
}

std::string Workspace::language_name(FileRef package, std::uint32_t language) const {
    if (package.kind != FileKind::Package) {
        return {};
    }
    const auto& languages = packages_.at(package.index).package->languages();
    const auto it = languages.find(language);
    return it != languages.end() ? it->second : std::to_string(language);
}

std::string Workspace::location_name(const MediaLocation& location) const {
    std::string name = file_name(location.file);
    if (location.file.kind == FileKind::Package) {
        const auto language = language_name(location.file, location.language);
        if (language != "sfx") {
            name += " · " + language;
        }
    }
    return name;
}

// ---------------------------------------------------------------- editing

std::vector<std::uint8_t> Workspace::stored_part(const MediaLocation& location,
                                                 std::span<const std::uint8_t> data) const {
    if (!location.prefetch) {
        return {data.begin(), data.end()};
    }
    // The bank keeps as much of the new file as it kept of the old one, and
    // at least its whole header.
    std::size_t size = location.size;
    for (const auto& change : changes_) {
        if (change.kind == ChangeKind::Media && same_copy(change.location, location)) {
            size = change.original.size();
        }
    }
    if (const auto info = wwiser::read_wem_info(data)) {
        size = std::max(size, info->data_offset);
    }
    size = std::min(size, data.size());
    return {data.begin(), data.begin() + static_cast<std::ptrdiff_t>(size)};
}

void Workspace::apply_media(const MediaLocation& location, std::span<const std::uint8_t> data) {
    switch (location.file.kind) {
        case FileKind::Bank:
            if (!wwiser::replace_media(*banks_.at(location.file.index).root, location.id, data)) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            return;
        case FileKind::Package:
            if (!packages_.at(location.file.index)
                     .package->replace(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(location.id),
                                       {data.begin(), data.end()}, location.language)) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            return;
        case FileKind::Media:
            media_.at(location.file.index).replacement = std::vector<std::uint8_t>(data.begin(), data.end());
            return;
    }
}

void Workspace::record_media(const MediaLocation& location, std::vector<std::uint8_t> original,
                             std::span<const std::uint8_t> stored, std::vector<std::uint8_t> replacement,
                             const std::filesystem::path& source) {
    const bool unchanged = std::ranges::equal(stored, original);
    const auto existing = std::ranges::find_if(changes_, [&](const Change& change) {
        return change.kind == ChangeKind::Media && same_copy(change.location, location);
    });
    if (existing != changes_.end()) {
        if (unchanged) {
            changes_.erase(existing);
        } else {
            existing->replacement = std::move(replacement);
            existing->source = source;
        }
        return;
    }
    if (unchanged) {
        return;
    }
    Change change;
    change.kind = ChangeKind::Media;
    change.file = location.file;
    change.location = location;
    change.source = source;
    change.original = std::move(original);
    change.replacement = std::move(replacement);
    changes_.push_back(std::move(change));
}

void Workspace::replace_copy(const MediaLocation& location, std::vector<std::uint8_t> data,
                             const std::filesystem::path& source) {
    const auto existing = std::ranges::find_if(changes_, [&](const Change& change) {
        return change.kind == ChangeKind::Media && same_copy(change.location, location);
    });
    auto original = existing != changes_.end() ? existing->original : media_bytes(location);
    const auto stored = stored_part(location, data);
    apply_media(location, stored);
    record_media(location, std::move(original), stored, std::move(data), source);
    unsaved_ = true;
    log(LogLevel::Info, std::format("{}.wem replaced in {}", location.id, location_name(location)));
}

std::size_t Workspace::replace_copies(MediaReplacement replacement) {
    std::size_t count = 0;
    for (const auto& location : locate_media(replacement.id)) {
        const bool other_language = replacement.language && location.file.kind == FileKind::Package &&
                                    location.language != *replacement.language;
        if (!other_language) {
            replace_copy(location, replacement.data, replacement.source);
            ++count;
        }
    }
    if (count > 0) {
        fit_music_length(replacement.id, replacement.data);
    }
    return count;
}

std::vector<std::size_t> Workspace::replace_media(std::vector<MediaReplacement> replacements) {
    std::vector<std::size_t> counts;
    counts.reserve(replacements.size());
    try {
        for (auto& replacement : replacements) {
            counts.push_back(replace_copies(std::move(replacement)));
        }
    } catch (...) {
        reindex();  // the copies replaced so far stay, with their changes
        throw;
    }
    reindex();
    return counts;
}

std::size_t Workspace::replace_media(std::int64_t id, std::vector<std::uint8_t> data,
                                     const std::filesystem::path& source, std::optional<std::uint32_t> language) {
    std::vector<MediaReplacement> replacements;
    replacements.push_back({id, std::move(data), source, language});
    return replace_media(std::move(replacements)).front();
}

void Workspace::fit_music_length(std::int64_t id, std::span<const std::uint8_t> wem) {
    const auto info = wwiser::read_wem_info(wem);
    if (!info || !info->samples || info->sample_rate == 0) {
        return;
    }
    const double duration_ms = static_cast<double>(*info->samples) * 1000.0 / info->sample_rate;
    const auto edits = wwiser::music_length_edits(roots(), id, duration_ms);
    for (const auto& edit : edits) {
        // The workspace owns the banks; the edits only point into them.
        record_field(const_cast<wwiser::Field&>(*edit.field), edit.value, id);
    }
    if (!edits.empty()) {
        log(LogLevel::Info, std::format("{}.wem: music length {:.3f} ms ({} fields)", id, duration_ms, edits.size()));
    }
}

void Workspace::record_field(wwiser::Field& field, wwiser::FieldValue value, std::int64_t media_id) {
    const auto bank = bank_index(field.root());
    if (!bank) {
        throw wwiser::Error("the field isn't in a loaded bank");
    }
    const auto existing = std::ranges::find_if(changes_, [&](const Change& change) {
        return change.kind == ChangeKind::Field && change.field == &field;
    });
    const auto original = existing != changes_.end() ? existing->original_value : field.value();
    field.set_value(value);
    unsaved_ = true;
    if (existing != changes_.end()) {
        if (value == original) {
            changes_.erase(existing);
        } else {
            existing->value = std::move(value);
        }
    } else if (value != original) {
        Change change;
        change.kind = ChangeKind::Field;
        change.file = {FileKind::Bank, *bank};
        change.field = &field;
        change.original_value = original;
        change.value = std::move(value);
        change.media_id = media_id;
        changes_.push_back(std::move(change));
    }
}

void Workspace::set_field(wwiser::Field& field, wwiser::FieldValue value) {
    record_field(field, std::move(value), 0);
    reindex();
}

void Workspace::set_weight(const wwiser::Object& container, std::int64_t sound, double weight) {
    const auto weights = playlist_weights(container);
    const auto item = std::ranges::find(weights, sound, &PlaylistWeight::sound);
    if (item == weights.end()) {
        throw wwiser::Error(std::format("{} has no weight for {}", wwiser::Hierarchy::id(container).value_or(0), sound));
    }
    // The workspace owns the banks; the playlist only points into them.
    record_field(const_cast<wwiser::Field&>(*item->field), weight_value(*item->field, weight), 0);
    if (const auto flag = weight_flag_edit(container)) {
        record_field(const_cast<wwiser::Field&>(*flag->field), flag->value, 0);
    }
    reindex();
}

void Workspace::revert_change(std::size_t index) {
    const Change change = changes_.at(index);
    if (change.kind == ChangeKind::Structure) {
        banks_.at(change.file.index).root = change.bank_before;
        if (const auto& added = change.added_media) {
            packages_.at(added->file.index)
                .package->remove(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(added->id), added->language);
        }
    } else if (change.kind == ChangeKind::Field) {
        change.field->set_value(change.original_value);
    } else if (change.file.kind == FileKind::Media) {
        media_.at(change.file.index).replacement.reset();
    } else {
        apply_media(change.location, change.original);
    }
    changes_.erase(changes_.begin() + static_cast<std::ptrdiff_t>(index));
    unsaved_ = true;
}

// Changes of a bank made before one of its structure changes are in the
// tree that change keeps: they wait for it. A structure change waits for
// every later change of its bank, whose fields are in its tree, and for the
// replacements of the .wem it added to a package.
std::vector<std::size_t> Workspace::blockers(std::size_t index) const {
    std::vector<std::size_t> found;
    const Change& change = changes_.at(index);
    if (change.file.kind != FileKind::Bank) {
        return found;
    }
    for (std::size_t later = index + 1; later < changes_.size(); ++later) {
        const Change& other = changes_[later];
        const bool same_bank = other.file == change.file &&
                               (other.kind == ChangeKind::Structure || change.kind == ChangeKind::Structure);
        const bool added_media =
            change.added_media && other.kind == ChangeKind::Media && other.location.id == change.added_media->id;
        if (same_bank || added_media) {
            found.push_back(later);
        }
    }
    return found;
}

std::optional<std::size_t> Workspace::revert_blocker(std::size_t change) const {
    const auto found = blockers(change);
    return found.empty() ? std::nullopt : std::optional(found.back());
}

void Workspace::check_revert(std::span<const std::size_t> indices) const {
    for (const auto index : indices) {
        for (const auto blocker : blockers(index)) {
            if (std::ranges::find(indices, blocker) == indices.end()) {
                throw wwiser::Error(
                    std::format("{}: revert the later structure change first", file_name(changes_[index].file)));
            }
        }
    }
}

// The changes of a .wem: its copies and the music lengths set with it.
std::vector<std::size_t> Workspace::linked_changes(std::int64_t media) const {
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < changes_.size(); ++i) {
        const Change& change = changes_[i];
        if ((change.kind == ChangeKind::Media && change.location.id == media) ||
            (change.kind == ChangeKind::Field && change.media_id == media)) {
            indices.push_back(i);
        }
    }
    return indices;
}

void Workspace::revert(std::size_t index) {
    const Change& change = changes_.at(index);
    const std::int64_t media = change.kind == ChangeKind::Media ? change.location.id : 0;
    const auto copies = std::ranges::count_if(changes_, [media](const Change& other) {
        return other.kind == ChangeKind::Media && other.location.id == media;
    });
    std::vector<std::size_t> reverted{index};
    if (media != 0 && copies == 1) {
        reverted = linked_changes(media);  // the music lengths go with the last copy
    }
    check_revert(reverted);
    revert_change(index);
    if (media != 0 && !media_changed(media)) {
        revert_media(media);  // the music lengths set with it
        return;
    }
    reindex();
}

void Workspace::revert_media(std::int64_t id) {
    check_revert(linked_changes(id));
    for (std::size_t i = changes_.size(); i-- > 0;) {
        const Change& change = changes_[i];
        const bool media = change.kind == ChangeKind::Media && change.location.id == id;
        const bool linked = change.kind == ChangeKind::Field && change.media_id == id;
        if (media || linked) {
            revert_change(i);
        }
    }
    reindex();
}

bool Workspace::media_changed(std::int64_t id) const {
    return std::ranges::any_of(changes_, [id](const Change& change) {
        return change.kind == ChangeKind::Media && change.location.id == id;
    });
}

bool Workspace::bank_changed(std::size_t bank) const {
    const FileRef file{FileKind::Bank, bank};
    return std::ranges::any_of(changes_, [file](const Change& change) { return change.file == file; });
}

bool Workspace::file_changed(FileRef file) const {
    const auto touches = [file](const Change& change) {
        return change.file == file || (change.added_media && change.added_media->file == file);
    };
    if (std::ranges::any_of(changes_, touches)) {
        return true;
    }
    return file.kind == FileKind::Package && std::ranges::any_of(packed_banks_, [&](const PackedBank& packed) {
               return packed.package == file.index && bank_changed(packed.bank);
           });
}

const Change* Workspace::field_change(const wwiser::Field& field) const {
    const auto it = std::ranges::find_if(changes_, [&field](const Change& change) {
        return change.kind == ChangeKind::Field && change.field == &field;
    });
    return it != changes_.end() ? &*it : nullptr;
}

std::vector<FileRef> Workspace::changed_files() const {
    std::vector<FileRef> files;
    const auto add = [&files](FileRef file) {
        if (std::ranges::find(files, file) == files.end()) {
            files.push_back(file);
        }
    };
    for (const auto& change : changes_) {
        add(change.file);
        if (change.added_media) {
            add(change.added_media->file);
        }
    }
    for (const auto& packed : packed_banks_) {
        if (bank_changed(packed.bank)) {
            add({FileKind::Package, packed.package});
        }
    }
    return files;
}

std::vector<PackedBankInput> Workspace::packed_bank_inputs(std::size_t package) const {
    std::vector<PackedBankInput> inputs;
    for (const auto& entry : packages_.at(package).package->entries(wwiser::PackageTable::Banks)) {
        if (auto input = packed_bank_input(package, entry)) {
            inputs.push_back(std::move(*input));
        }
    }
    return inputs;
}

std::vector<std::filesystem::path> Workspace::package_folders() const {
    std::vector<std::filesystem::path> folders;
    for (const auto& package : packages_) {
        auto folder = package.input.file.parent_path();
        if (std::ranges::find(folders, folder) == folders.end()) {
            folders.push_back(std::move(folder));
        }
    }
    return folders;
}

std::vector<FileRef> Workspace::saved_files() const {
    auto files = changed_files();
    std::erase_if(files, [this](FileRef file) { return file.kind == FileKind::Bank && banks_[file.index].in_package; });
    return files;
}

std::vector<Issue> Workspace::check() const {
    std::vector<Issue> issues;
    for (std::size_t i = 0; i < changes_.size(); ++i) {
        const auto found = check_change(changes_[i], i);
        issues.insert(issues.end(), found.begin(), found.end());
        if (changes_[i].kind == ChangeKind::Media && changes_[i].location.prefetch) {
            const auto copies = locate_media(changes_[i].location.id);
            const bool streamed = std::ranges::any_of(
                copies, [](const MediaLocation& copy) { return copy.file.kind != FileKind::Bank; });
            if (!streamed) {
                issues.push_back({IssueKind::StreamedPartMissing, i, std::nullopt, std::nullopt});
            }
        }
        if (first_streamed_in_bank(changes_[i])) {
            issues.push_back({IssueKind::FirstStreamedInBank, i, std::nullopt, std::nullopt});
        }
    }
    return issues;
}

// A streamed sound added to a bank whose loaded version streamed nothing.
// A game that opens the package of a bank only when SoundbanksInfo lists
// streamed files for it won't open one here, and the sound stays silent.
bool Workspace::first_streamed_in_bank(const Change& change) const {
    if (change.kind != ChangeKind::Structure || change.structure != StructureEdit::VariantAdded ||
        !change.added_media) {
        return false;
    }
    // the first structure change of the bank keeps the bank as it was loaded
    const auto first = std::ranges::find_if(changes_, [&change](const Change& other) {
        return other.kind == ChangeKind::Structure && other.file == change.file;
    });
    return first->bank_before && streamed_media(*first->bank_before).empty();
}

// ---------------------------------------------------------------- structure

std::size_t Workspace::bank_of(const wwiser::Object& object) const {
    const auto bank = bank_index(object.root());
    if (!bank) {
        throw wwiser::Error("the object isn't in a loaded bank");
    }
    return *bank;
}

void Workspace::replace_bank(std::size_t bank, std::unique_ptr<wwiser::Root> root, Change change) {
    root->set_names(names_);
    change.kind = ChangeKind::Structure;
    change.file = {FileKind::Bank, bank};
    change.bank_before = std::exchange(banks_.at(bank).root, std::shared_ptr<wwiser::Root>(std::move(root)));
    changes_.push_back(std::move(change));
    unsaved_ = true;
    reindex();
}

std::optional<std::size_t> Workspace::stream_package(const wwiser::Object& like) const {
    for (const auto& source : wwiser::Hierarchy::sources(like)) {
        for (const auto& copy : locate_media(source.source_id)) {
            if (copy.file.kind == FileKind::Package) {
                return copy.file.index;
            }
        }
    }
    const auto bank = bank_index(like.root());
    if (!bank) {
        return std::nullopt;
    }
    if (const auto packages = bank_packages(*bank); !packages.empty()) {
        return packages.front().index;
    }
    const auto stem = banks_[*bank].input.file.stem();
    for (std::size_t i = 0; i < packages_.size(); ++i) {
        if (packages_[i].input.file.stem() == stem) {
            return i;
        }
    }
    return std::nullopt;
}

// The language of the .wem of `like` in the package; "sfx" (0) without one.
std::uint32_t Workspace::stream_language(std::size_t package, const wwiser::Object& like) const {
    for (const auto& source : wwiser::Hierarchy::sources(like)) {
        for (const auto& copy : locate_media(source.source_id)) {
            if (copy.file == FileRef{FileKind::Package, package}) {
                return copy.language;
            }
        }
    }
    return 0;
}

// As much of the start as the bank keeps of the .wem of `like`, and at least
// the header (with the seek table) of the new one.
std::size_t Workspace::prefetch_size(const wwiser::Object& like, std::span<const std::uint8_t> wem) const {
    std::size_t size = 0;
    for (const auto& source : wwiser::Hierarchy::sources(like)) {
        for (const auto& copy : locate_media(source.source_id)) {
            if (copy.file.kind == FileKind::Bank && copy.prefetch) {
                size = std::max(size, copy.size);
            }
        }
    }
    if (const auto info = wwiser::read_wem_info(wem)) {
        size = std::max(size, info->data_offset);
    }
    return std::min(size, wem.size());
}

void Workspace::add_streamed_media(std::size_t package, Change& change, const wwiser::Object& like,
                                   std::span<const std::uint8_t> wem) {
    const auto language = stream_language(package, like);
    if (!packages_.at(package).package->add(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(change.media),
                                            {wem.begin(), wem.end()}, language)) {
        throw wwiser::Error(std::format("{} already has {}.wem", file_name({FileKind::Package, package}), change.media));
    }
    change.added_media = MediaLocation{{FileKind::Package, package}, change.media, language, wem.size(), false};
}

std::int64_t Workspace::add_variant(const wwiser::Object& container, const wwiser::Object& like,
                                    std::vector<std::uint8_t> wem, const std::filesystem::path& source,
                                    const VariantOptions& options) {
    const auto bank = bank_of(container);
    if (bank_of(like) != bank) {
        throw wwiser::Error("the sound isn't in the bank of the container");
    }
    // Free among every open file: the game loads them together.
    auto used = used_ids(roots());
    for (const auto& package : packages_) {
        for (const auto& entry : package.package->entries()) {
            used.insert(static_cast<std::int64_t>(entry.id));
        }
    }
    for (const auto& media : media_) {
        used.insert(media.id);
    }
    const auto container_id = wwiser::Hierarchy::id(container).value_or(0);
    const auto seed = std::format("{}/{}/{}", banks_[bank].root->bank_name(), container_id,
                                  path_to_utf8(source.filename()));
    NewVariant variant{container_id, wwiser::Hierarchy::id(like).value_or(0), 0, 0, wem};
    variant.sound = free_id(used, seed + "/sound");
    used.insert(variant.sound);
    variant.media = free_id(used, seed + "/media");
    variant.storage = options.storage;
    variant.switch_id = options.switch_id;
    const bool in_package = options.storage != wwiser::MediaStorage::Bank;
    if (in_package && !options.package) {
        throw wwiser::Error("a streamed sound needs a package to stream from");
    }
    if (options.storage == wwiser::MediaStorage::Prefetch) {
        variant.prefetch = prefetch_size(like, wem);
    }

    auto root = with_variant(*banks_[bank].root, variant);
    Change change;
    change.structure = StructureEdit::VariantAdded;
    change.container = container_id;
    change.object = variant.sound;
    change.media = variant.media;
    change.switch_id = options.switch_id;
    change.source = source;
    if (in_package) {
        add_streamed_media(*options.package, change, like, wem);
    }
    const std::string place =
        in_package ? file_name({FileKind::Package, *options.package}) : file_name({FileKind::Bank, bank});
    change.replacement = std::move(wem);
    replace_bank(bank, std::move(root), std::move(change));
    log(LogLevel::Info, std::format("{}: sound {} with {}.wem in {} ({}) added to {}", file_name({FileKind::Bank, bank}),
                                    variant.sound, variant.media, place, path_to_utf8(source.filename()),
                                    container_id));
    return variant.sound;
}

std::vector<wwiser::DroppedReference> Workspace::remove_variant(const wwiser::Object& container, const wwiser::Object& sound,
                                                       bool drop_references) {
    const auto bank = bank_of(container);
    if (bank_of(sound) != bank) {
        throw wwiser::Error("the sound isn't in the bank of the container");
    }
    const auto container_id = wwiser::Hierarchy::id(container).value_or(0);
    const auto sound_id = wwiser::Hierarchy::id(sound).value_or(0);
    const auto sources = wwiser::Hierarchy::sources(sound);

    auto removed = without_variant(*banks_[bank].root, container_id, sound_id, drop_references);
    Change change;
    change.structure = StructureEdit::VariantRemoved;
    change.container = container_id;
    change.object = sound_id;
    change.media = sources.empty() ? 0 : sources.front().source_id;
    change.dropped = removed.references;
    replace_bank(bank, std::move(removed.bank), std::move(change));
    const auto changed = std::ranges::count_if(
        removed.references, [](const wwiser::DroppedReference& reference) { return reference.fix != wwiser::ReferenceFix::Kept; });
    log(LogLevel::Info, std::format("{}: sound {} removed from {}, other references removed: {}",
                                    file_name({FileKind::Bank, bank}), sound_id, container_id, changed));
    return removed.references;
}

std::vector<wwiser::Reference> Workspace::references(std::int64_t id) const {
    return wwiser::references(roots(), id);
}

// ---------------------------------------------------------------- banks in packages

std::vector<FileRef> Workspace::bank_packages(std::size_t bank) const {
    std::vector<FileRef> files;
    for (const auto& packed : packed_banks_) {
        const FileRef file{FileKind::Package, packed.package};
        if (packed.bank == bank && std::ranges::find(files, file) == files.end()) {
            files.push_back(file);
        }
    }
    return files;
}

std::optional<std::size_t> Workspace::packed_bank(std::size_t package, const wwiser::PackageEntry& entry) const {
    for (const auto& packed : packed_banks_) {
        if (packed.package == package && packed.language == entry.language_id &&
            banks_.at(packed.bank).root->id() == static_cast<std::int64_t>(entry.id)) {
            return packed.bank;
        }
    }
    return std::nullopt;
}

bool Workspace::packed_copy_changed(std::size_t package, const wwiser::PackageEntry& entry) const {
    const auto bank = packed_bank(package, entry);
    return bank && bank_changed(*bank);
}

std::optional<std::size_t> Workspace::home_package(std::size_t bank) const {
    if (!banks_.at(bank).in_package) {
        return std::nullopt;
    }
    const auto packed = std::ranges::find(packed_banks_, bank, &PackedBank::bank);
    return packed != packed_banks_.end() ? std::optional(packed->package) : std::nullopt;
}

std::optional<PackedBankInput> Workspace::packed_bank_input(std::size_t package,
                                                            const wwiser::PackageEntry& entry) const {
    if (packed_bank(package, entry)) {
        return std::nullopt;
    }
    const auto& file = packages_.at(package);
    std::string name = std::to_string(entry.id);
    if (names_) {
        if (const auto* row = names_->row(static_cast<std::int64_t>(entry.id)); row && row->hashname) {
            name = file_safe(*row->hashname);
        }
    }
    // Language banks lie in the folder of their language.
    auto folder = file.input.file.parent_path();
    const auto language = language_name({FileKind::Package, package}, entry.language_id);
    if (!language.empty() && language != "sfx" && path_to_utf8(folder.filename()) != language) {
        folder /= wwiser::utf8_to_path(language);
    }
    PackedBankInput input;
    input.input = {folder / wwiser::utf8_to_path(name + ".bnk"), file.input.base, FileKind::Bank,
                   file.input.in_folder};
    input.slot = {package, entry.language_id};
    input.bytes = file.package->bytes(entry);
    return input;
}

// ---------------------------------------------------------------- saving

std::filesystem::path Workspace::output_path(FileRef file, const SaveOptions& options) const {
    const auto& source = input(file);
    if (options.target == SaveTarget::InPlace) {
        return source.file;
    }
    if (options.keep_structure) {
        if (const auto relative = relative_below(source.file, source.base)) {
            return options.folder / *relative;
        }
    }
    return options.folder / source.file.filename();
}

void Workspace::write_file(FileRef file, const std::filesystem::path& out) {
    switch (file.kind) {
        case FileKind::Bank:
            wwiser::write_bank_file(*banks_.at(file.index).root, out);
            return;
        case FileKind::Package:
            packages_.at(file.index).package->save(out);
            return;
        case FileKind::Media: {
            const auto& media = media_.at(file.index);
            if (media.replacement) {
                write_bytes(out, *media.replacement);
            }
            return;
        }
    }
}

std::optional<std::string> Workspace::verify_file(FileRef file, const std::filesystem::path& out) const {
    switch (file.kind) {
        case FileKind::Bank: {
            const auto& root = *banks_.at(file.index).root;
            // The copy lies elsewhere: an encrypted bank is read with its own key.
            wwiser::ParseOptions options;
            if (const auto key = root.reader().xorpad(); !key.empty()) {
                options.xorpad.emplace(key.begin(), key.end());
            }
            const auto again = wwiser::parse_bank_file(out, options);
            if (again->error_count() > root.error_count()) {
                return std::format("{} errors after reading it again", again->error_count());
            }
            return std::nullopt;
        }
        case FileKind::Package: {
            const auto again = wwiser::Package::read_entries(out);
            if (again.size() != packages_.at(file.index).package->entries().size()) {
                return "other entries after reading it again";
            }
            return std::nullopt;
        }
        case FileKind::Media: break;
    }
    const auto& media = media_.at(file.index);
    if (media.replacement && std::filesystem::file_size(out) != media.replacement->size()) {
        return "other size after writing";
    }
    return std::nullopt;
}

// The game's packages hold a copy of their loose bank; the bank file read
// from disk tells it is the same bank. The banks opened from a package keep
// their entry.
void Workspace::find_packed_banks() {
    std::erase_if(packed_banks_, [this](const PackedBank& packed) { return !banks_.at(packed.bank).in_package; });
    for (std::size_t b = 0; b < banks_.size(); ++b) {
        const auto id = banks_[b].root->id();
        if (!id || banks_[b].in_package) {
            continue;
        }
        std::optional<std::vector<std::uint8_t>> loose;  // read for the first package with that id
        for (std::size_t p = 0; p < packages_.size(); ++p) {
            const auto& package = *packages_[p].package;
            for (const auto& entry : package.entries(wwiser::PackageTable::Banks)) {
                if (static_cast<std::int64_t>(entry.id) != *id || packed_bank(p, entry)) {
                    continue;  // another bank, or one opened from this entry
                }
                if (!loose) {
                    loose = read_bytes(banks_[b].input.file);
                }
                if (std::ranges::equal(package.bytes(entry), *loose)) {
                    packed_banks_.push_back({b, p, entry.language_id});
                }
            }
        }
    }
}

// Each package copy as its bank is now; the packages that changed.
std::vector<FileRef> Workspace::update_packed_banks() {
    std::vector<FileRef> updated;
    for (const auto& packed : packed_banks_) {
        const auto& root = *banks_.at(packed.bank).root;
        auto& package = *packages_.at(packed.package).package;
        const auto* entry = package.find(wwiser::PackageTable::Banks, static_cast<std::uint64_t>(*root.id()),
                                         packed.language);
        auto bytes = wwiser::write_bank(root);
        if (!entry || std::ranges::equal(package.bytes(*entry), bytes)) {
            continue;
        }
        package.replace(wwiser::PackageTable::Banks, entry->id, std::move(bytes), packed.language);
        const FileRef file{FileKind::Package, packed.package};
        if (std::ranges::find(updated, file) == updated.end()) {
            updated.push_back(file);
        }
        log(LogLevel::Info, std::format("{}: its copy in {} updated", root.filename(), file_name(file)));
    }
    return updated;
}

std::vector<FileRef> Workspace::files_to_save() {
    auto files = saved_files();
    for (const FileRef package : update_packed_banks()) {
        if (std::ranges::find(files, package) == files.end()) {
            files.push_back(package);
        }
    }
    return files;
}

SaveReport Workspace::save(const SaveOptions& options) {
    SaveReport report;
    for (const FileRef file : files_to_save()) {
        const auto out = output_path(file, options);
        try {
            if (options.target == SaveTarget::InPlace) {
                auto backup = out;
                backup += ".bak";
                if (!std::filesystem::exists(backup)) {
                    std::filesystem::copy_file(out, backup);
                }
            } else if (out.has_parent_path()) {
                std::filesystem::create_directories(out.parent_path());
            }
            write_file(file, out);
            report.written.push_back(out);
            if (options.verify) {
                if (const auto problem = verify_file(file, out)) {
                    report.errors.push_back(std::format("{}: {}", path_to_utf8(out), *problem));
                }
            }
            log(LogLevel::Info, std::format("written {}", path_to_utf8(out)));
        } catch (const std::exception& e) {
            report.errors.push_back(std::format("{}: {}", path_to_utf8(out), e.what()));
        }
    }
    for (const auto& error : report.errors) {
        log(LogLevel::Error, error);
    }
    if (report.errors.empty()) {
        unsaved_ = false;
        if (options.target == SaveTarget::InPlace) {
            changes_.clear();  // the files on disk are the new originals, their .bak the old ones
        }
    }
    return report;
}

}  // namespace wq
