// Workspace: the banks kept in packages, and saving.

#include "core/workspace.h"

#include "core/files.h"
#include "core/parallel.h"

#include <wwiser/errors.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <exception>
#include <format>
#include <iterator>
#include <string_view>
#include <utility>

namespace wq {
namespace {

using wwiser::LogLevel;
using wwiser::path_to_utf8;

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

bool same_path(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code error;
    if (std::filesystem::exists(a, error) && !error && std::filesystem::exists(b, error) && !error) {
        const bool equivalent = std::filesystem::equivalent(a, b, error);
        if (!error) {
            return equivalent;
        }
    }
    return file_key(a) == file_key(b);
}
}  // namespace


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
    const auto home = home_packed_bank(bank);
    return home ? std::optional(home->first) : std::nullopt;
}

std::optional<std::pair<std::size_t, std::uint32_t>> Workspace::home_packed_bank(std::size_t bank) const {
    if (!banks_.at(bank).in_package) {
        return std::nullopt;
    }
    const auto packed = std::ranges::find(packed_banks_, bank, &PackedBank::bank);
    return packed != packed_banks_.end() ? std::optional(std::pair{packed->package, packed->language}) : std::nullopt;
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
    return PackedBankInput{
        {folder / wwiser::utf8_to_path(name + ".bnk"), file.input.base, FileKind::Bank, file.input.in_folder},
        {package, entry.language_id, entry.id},
        *file.package,
        entry,
    };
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

// The bank saved in place, the bytes kept for reverting and redoing its
// changes, or another bank/package opened from the folder the mod is saved to.
void Workspace::load_from_disk(const std::filesystem::path& file, std::optional<std::size_t> skip_package) {
    const auto reads = [&file](const std::optional<wwiser::DiskBytes>& disk) {
        return disk && same_path(disk->file, file);
    };
    for (auto& bank : banks_) {
        if (reads(bank.root->reader().disk())) {
            bank.root->reader().load_from_disk();
        }
    }
    auto changes = history_.changes();
    for (auto& change : changes_) {
        changes.push_back(&change);
    }
    for (Change* change : changes) {
        for (const auto& image : {change->bank_before, change->bank_after}) {
            if (image && reads(image->disk())) {
                image->load_from_disk();
            }
        }
    }
    for (std::size_t i = 0; i < packages_.size(); ++i) {
        if (i == skip_package) {
            continue;
        }
        auto& package = *packages_[i].package;
        if (!package.source().empty() && same_path(package.source(), file)) {
            package.load_from_disk();
        }
    }
}

std::optional<std::string> Workspace::verify_file(FileRef file, const std::filesystem::path& out) const {
    switch (file.kind) {
        case FileKind::Bank: {
            const auto& root = *banks_.at(file.index).root;
            // The copy lies elsewhere: an encrypted bank is read with its own key.
            wwiser::ParseOptions options{.search_xorpad = false};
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

std::vector<std::string> Workspace::verify_files(
    std::span<const std::pair<FileRef, std::filesystem::path>> files) const {
    std::vector<std::optional<std::string>> problems(files.size());
    parallel_for(files.size(), [&](std::size_t i) {
        try {
            problems[i] = verify_file(files[i].first, files[i].second);
        } catch (const std::exception& e) {
            problems[i] = e.what();
        }
    });
    std::vector<std::string> errors;
    for (std::size_t i = 0; i < files.size(); ++i) {
        if (problems[i]) {
            errors.push_back(std::format("{}: {}", path_to_utf8(files[i].second), *problems[i]));
        }
    }
    return errors;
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
    struct Staged {
        FileRef file;
        std::filesystem::path out;
        std::filesystem::path temp;
        bool staged = false;
        bool committed = false;
    };

    SaveReport report;
    std::vector<Staged> targets;
    for (const FileRef file : files_to_save()) {
        const auto out = output_path(file, options);
        targets.push_back({file, out, unique_part_path(out)});
    }
    const auto cleanup_temp = [&targets] {
        for (const auto& target : targets) {
            if (target.staged && !target.committed) {
                std::error_code ignored;
                std::filesystem::remove(target.temp, ignored);
            }
        }
    };

    // Phase 1: back up originals (in-place) and stage every file without replacing any target.
    for (auto& target : targets) {
        try {
            if (options.target == SaveTarget::InPlace) {
                auto backup = target.out;
                backup += ".bak";
                if (!std::filesystem::exists(backup)) {
                    std::filesystem::copy_file(target.out, backup);
                }
            } else if (target.out.has_parent_path()) {
                std::filesystem::create_directories(target.out.parent_path());
            }
            switch (target.file.kind) {
                case FileKind::Bank: {
                    const auto bytes = wwiser::write_bank(*banks_.at(target.file.index).root);
                    write_bytes(target.temp, bytes);
                    break;
                }
                case FileKind::Package: packages_.at(target.file.index).package->write_to(target.temp); break;
                case FileKind::Media: {
                    const auto& media = media_.at(target.file.index);
                    if (media.replacement) {
                        write_bytes(target.temp, *media.replacement);
                    } else {
                        continue;
                    }
                    break;
                }
            }
            target.staged = true;
        } catch (const std::exception& e) {
            report.errors.push_back(std::format("{}: {}", path_to_utf8(target.out), e.what()));
        }
    }
    if (!report.errors.empty()) {
        cleanup_temp();
        for (const auto& error : report.errors) {
            log(LogLevel::Error, error);
        }
        return report;
    }

    // Phase 2: preload any disk-backed handles aliasing each target and commit.
    std::vector<std::pair<FileRef, std::filesystem::path>> written;
    for (auto& target : targets) {
        if (!target.staged) {
            continue;
        }
        try {
            const bool in_place_own_pkg = options.target == SaveTarget::InPlace &&
                                          target.file.kind == FileKind::Package &&
                                          !packages_.at(target.file.index).package->source().empty() &&
                                          same_path(target.out, packages_.at(target.file.index).package->source());
            load_from_disk(target.out, in_place_own_pkg ? std::optional(target.file.index) : std::nullopt);
            if (in_place_own_pkg) {
                packages_.at(target.file.index).package->commit_temp(target.temp, target.out);
            } else {
                std::filesystem::rename(target.temp, target.out);
            }
            target.committed = true;
            report.written.push_back(target.out);
            written.emplace_back(target.file, target.out);
            log(LogLevel::Info, std::format("written {}", path_to_utf8(target.out)));
        } catch (const std::exception& e) {
            report.errors.push_back(std::format("{}: {}", path_to_utf8(target.out), e.what()));
        }
    }
    cleanup_temp();
    if (options.verify) {
        std::ranges::move(verify_files(written), std::back_inserter(report.errors));
    }
    for (const auto& error : report.errors) {
        log(LogLevel::Error, error);
    }
    if (report.errors.empty()) {
        unsaved_ = false;
        if (options.target == SaveTarget::InPlace) {
            changes_.clear();  // the files on disk are the new originals, their .bak the old ones
            history_.clear();
        }
    }
    return report;
}

}  // namespace wq
