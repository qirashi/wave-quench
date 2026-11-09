#include "core/workspace.h"

#include "core/media.h"
#include "core/music_length.h"
#include "core/node_text.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/parser.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <tuple>

namespace wwtools {
namespace {

using wwiser::LogLevel;
using wwiser::path_to_utf8;

bool same_copy(const MediaLocation& a, const MediaLocation& b) {
    return a.file == b.file && a.id == b.id && a.language == b.language;
}

bool location_less(const MediaLocation& a, const MediaLocation& b) {
    return std::tuple(a.file.kind, a.file.index, a.language) < std::tuple(b.file.kind, b.file.index, b.language);
}

std::vector<std::uint8_t> read_file(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw wwiser::Error("can't open " + path_to_utf8(file));
    }
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_bytes(const std::filesystem::path& file, std::span<const std::uint8_t> data) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!out) {
        throw wwiser::Error("can't write " + path_to_utf8(file));
    }
}

std::optional<BankMediaEntry> find_entry(const wwiser::Root& bank, std::int64_t id) {
    for (const auto& entry : bank_media_entries(bank)) {
        if (entry.id == id) {
            return entry;
        }
    }
    return std::nullopt;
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

}  // namespace

NameCoverage name_coverage(std::span<const wwiser::Root* const> banks, wwiser::Names& names) {
    NameCoverage coverage;
    for (const auto* bank : banks) {
        for (const auto* item : hirc_items(*bank)) {
            const auto* field = id_field(*item);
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

bool Workspace::is_open(const std::filesystem::path& file) const {
    std::error_code error;
    for (const auto& path : files()) {
        if (std::filesystem::equivalent(path, file, error)) {
            return true;
        }
    }
    return false;
}

void Workspace::add(LoadBatch batch) {
    const auto skip = [this](const InputFile& input) {
        if (!is_open(input.file)) {
            return false;
        }
        log(LogLevel::Info, std::format("{}: already open", path_to_utf8(input.file.filename())));
        return true;
    };
    for (auto& bank : batch.banks) {
        if (!skip(bank.input)) {
            bank.root->set_names(names_);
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
        files.push_back(bank.input.file);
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
            for (const auto& entry : bank_media_entries(root)) {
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
            const auto bytes = bank_media_bytes(root, *entry);
            return {bytes.begin(), bytes.end()};
        }
        case FileKind::Package: {
            const auto& package = *packages_.at(location.file.index).package;
            const auto* entry = package.find(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(location.id),
                                             location.language);
            if (!entry) {
                throw wwiser::Error(std::format("{} has no {}.wem", file_name(location.file), location.id));
            }
            const auto bytes = package.bytes(*entry);
            return {bytes.begin(), bytes.end()};
        }
        case FileKind::Media: break;
    }
    const auto& media = media_.at(location.file.index);
    return media.replacement ? *media.replacement : read_file(media.input.file);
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
    if (const auto info = read_wem_info(data)) {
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

void Workspace::replace_media_at(const MediaLocation& location, std::vector<std::uint8_t> data,
                                 const std::filesystem::path& source) {
    replace_copy(location, std::move(data), source);
    reindex();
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
    const auto info = read_wem_info(wem);
    if (!info || !info->samples || info->sample_rate == 0) {
        return;
    }
    const double duration_ms = static_cast<double>(*info->samples) * 1000.0 / info->sample_rate;
    const auto edits = music_length_edits(roots(), id, duration_ms);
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

void Workspace::revert_change(std::size_t index) {
    const Change change = changes_.at(index);
    if (change.kind == ChangeKind::Field) {
        change.field->set_value(change.original_value);
    } else if (change.file.kind == FileKind::Media) {
        media_.at(change.file.index).replacement.reset();
    } else {
        apply_media(change.location, change.original);
    }
    changes_.erase(changes_.begin() + static_cast<std::ptrdiff_t>(index));
    unsaved_ = true;
}

void Workspace::revert(std::size_t index) {
    const Change& change = changes_.at(index);
    const std::int64_t media = change.kind == ChangeKind::Media ? change.location.id : 0;
    revert_change(index);
    if (media != 0 && !media_changed(media)) {
        revert_media(media);  // the music lengths set with it
        return;
    }
    reindex();
}

void Workspace::revert_media(std::int64_t id) {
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

bool Workspace::file_changed(FileRef file) const {
    return std::ranges::any_of(changes_, [file](const Change& change) { return change.file == file; });
}

const Change* Workspace::field_change(const wwiser::Field& field) const {
    const auto it = std::ranges::find_if(changes_, [&field](const Change& change) {
        return change.kind == ChangeKind::Field && change.field == &field;
    });
    return it != changes_.end() ? &*it : nullptr;
}

std::vector<FileRef> Workspace::changed_files() const {
    std::vector<FileRef> files;
    for (const auto& change : changes_) {
        if (std::ranges::find(files, change.file) == files.end()) {
            files.push_back(change.file);
        }
    }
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
    }
    return issues;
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

void Workspace::write_file(FileRef file, const std::filesystem::path& out) const {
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
            const auto again = wwiser::parse_bank_file(out);
            if (again->error_count() > root.error_count()) {
                return std::format("{} errors after reading it again", again->error_count());
            }
            return std::nullopt;
        }
        case FileKind::Package: {
            const auto again = wwiser::Package::load(out);
            if (again.entries().size() != packages_.at(file.index).package->entries().size()) {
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
// from disk tells it is the same bank.
void Workspace::find_packed_banks() {
    packed_banks_.clear();
    for (std::size_t b = 0; b < banks_.size(); ++b) {
        const auto id = banks_[b].root->id();
        if (!id) {
            continue;
        }
        std::optional<std::vector<std::uint8_t>> loose;  // read for the first package with that id
        for (std::size_t p = 0; p < packages_.size(); ++p) {
            const auto& package = *packages_[p].package;
            for (const auto& entry : package.entries(wwiser::PackageTable::Banks)) {
                if (static_cast<std::int64_t>(entry.id) != *id) {
                    continue;
                }
                if (!loose) {
                    loose = read_file(banks_[b].input.file);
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
    auto files = changed_files();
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

}  // namespace wwtools
