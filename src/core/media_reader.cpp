#include "core/media_reader.h"

#include "core/files.h"

#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/package.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>

#include <format>

namespace wq {
namespace {

void check_disk_unchanged(const wwiser::DiskBytes& disk) {
    std::error_code error;
    const auto size = std::filesystem::file_size(disk.file, error);
    const auto time = error ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(disk.file, error);
    if (error || size != disk.file_size || time != disk.file_time) {
        throw wwiser::ReaderError(std::format("{} changed on disk after it was read", wwiser::path_to_utf8(disk.file)));
    }
}

const wwiser::Field* data_payload_field(const wwiser::Root& root) {
    for (const wwiser::Node* child : root.children()) {
        if (child->kind() == wwiser::NodeKind::Object && child->name() == "DataChunk") {
            return wwiser::direct_field(*static_cast<const wwiser::Object*>(child), "pData");
        }
    }
    return nullptr;
}

}  // namespace

std::vector<std::uint8_t> MediaReader::StreamCache::read(const std::filesystem::path& file, std::uint64_t offset,
                                                         std::size_t size) {
    if (size == 0) {
        return {};
    }
    if (current_ != &file || !stream_.is_open()) {
        stream_.close();
        stream_.clear();
        stream_.open(file, std::ios::binary);
        if (!stream_) {
            current_ = nullptr;
            throw wwiser::ReaderError(std::format("can't open {}", wwiser::path_to_utf8(file)));
        }
        current_ = &file;
    }
    stream_.clear();
    stream_.seekg(static_cast<std::streamoff>(offset));
    std::vector<std::uint8_t> out(size);
    stream_.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
    if (!stream_) {
        stream_.close();
        stream_.clear();
        current_ = nullptr;
        throw wwiser::ReaderError(
            std::format("can't read 0x{:x} bytes at 0x{:x} of {}", size, offset, wwiser::path_to_utf8(file)));
    }
    return out;
}

std::size_t MediaReader::PackageKeyHash::operator()(const PackageKey& key) const noexcept {
    const std::size_t h1 = std::hash<std::uint64_t>{}(key.id);
    const std::size_t h2 = std::hash<std::uint32_t>{}(key.language);
    return h1 ^ (h2 + 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2));
}

MediaReader::MediaReader(const Workspace& workspace)
    : workspace_(workspace),
      banks_(workspace.banks().size()),
      packages_(workspace.packages().size()),
      bank_once_(workspace.banks().size()),
      package_once_(workspace.packages().size()) {}

void MediaReader::init_bank(std::size_t index) const {
    std::call_once(bank_once_.at(index), [this, index] {
        const auto& root = *workspace_.banks().at(index).root;
        BankIndex built;
        const auto entries = wwiser::bank_media(root);
        built.media.reserve(entries.size());
        for (const auto& entry : entries) {
            built.media.try_emplace(entry.id, entry);
        }

        const wwiser::Field* payload = data_payload_field(root);
        const auto disk = root.reader().disk();
        if (payload != nullptr && !payload->edited_bytes() && disk && payload->offset() >= disk->offset &&
            payload->offset() <= disk->offset + disk->size &&
            payload->size() <= disk->offset + disk->size - payload->offset()) {
            check_disk_unchanged(*disk);
            built.mode = BankMode::Disk;
            built.disk_file = disk->file;
            built.data_file_offset = disk->file_offset + (payload->offset() - disk->offset);
        } else if (payload != nullptr &&
                   (payload->edited_bytes() || root.reader().in_memory(payload->offset(), payload->size()))) {
            built.mode = BankMode::Memory;
            built.memory_payload = payload->bytes();
        } else {
            built.mode = BankMode::Fallback;
        }
        banks_[index] = std::move(built);
    });
}

void MediaReader::init_package(std::size_t index) const {
    std::call_once(package_once_.at(index), [this, index] {
        const auto& pkg = *workspace_.packages().at(index).package;
        PackageIndex built;
        if (!pkg.source().empty() && !pkg.edited()) {
            pkg.check_source();
            built.direct = true;
            built.disk_file = pkg.source();
            const auto& all = pkg.entries();
            built.entries.reserve(all.size());
            for (const auto& entry : all) {
                if (entry.table == wwiser::PackageTable::Sounds) {
                    built.entries.try_emplace(PackageKey{entry.id, entry.language_id}, Slice{entry.offset, entry.size});
                }
            }
        }
        packages_[index] = std::move(built);
    });
}

std::vector<std::uint8_t> MediaReader::read(const MediaLocation& location, StreamCache& cache) const {
    switch (location.file.kind) {
        case FileKind::Bank: {
            init_bank(location.file.index);
            const auto& bank = banks_[location.file.index];
            const auto found = bank.media.find(location.id);
            if (found == bank.media.end()) {
                throw wwiser::Error(std::format("{} has no {}.wem", workspace_.file_name(location.file), location.id));
            }
            const auto& entry = found->second;
            switch (bank.mode) {
                case BankMode::Disk:
                    if (const auto disk = workspace_.banks().at(location.file.index).root->reader().disk()) {
                        check_disk_unchanged(*disk);
                    }
                    return cache.read(bank.disk_file, bank.data_file_offset + entry.offset, entry.size);
                case BankMode::Memory: {
                    if (entry.offset > bank.memory_payload.size() ||
                        entry.size > bank.memory_payload.size() - entry.offset) {
                        throw wwiser::Error(std::format("DIDX entry {} is outside DATA", entry.id));
                    }
                    const auto part = bank.memory_payload.subspan(entry.offset, entry.size);
                    return {part.begin(), part.end()};
                }
                case BankMode::Fallback: {
                    const std::lock_guard lock(fallback_mutex_);
                    return wwiser::media_bytes(*workspace_.banks().at(location.file.index).root, entry);
                }
            }
            break;
        }
        case FileKind::Package: {
            init_package(location.file.index);
            const auto& pkg = packages_[location.file.index];
            if (pkg.direct) {
                workspace_.packages().at(location.file.index).package->check_source();
                const auto found = pkg.entries.find(PackageKey{static_cast<std::uint64_t>(location.id), location.language});
                if (found == pkg.entries.end()) {
                    throw wwiser::Error(
                        std::format("{} has no {}.wem", workspace_.file_name(location.file), location.id));
                }
                const auto& slice = found->second;
                return cache.read(pkg.disk_file, slice.offset, static_cast<std::size_t>(slice.size));
            }
            const std::lock_guard lock(fallback_mutex_);
            return workspace_.media_bytes(location);
        }
        case FileKind::Media: {
            const auto& media = workspace_.media_files().at(location.file.index);
            return media.replacement ? *media.replacement : read_bytes(media.input.file);
        }
    }
    throw wwiser::Error("unknown file kind");
}

std::uint64_t MediaReader::sort_offset(const MediaLocation& location) const {
    try {
        switch (location.file.kind) {
            case FileKind::Bank: {
                init_bank(location.file.index);
                const auto& bank = banks_[location.file.index];
                if (bank.mode != BankMode::Disk) {
                    return 0;
                }
                const auto found = bank.media.find(location.id);
                return found != bank.media.end() ? bank.data_file_offset + found->second.offset : 0;
            }
            case FileKind::Package: {
                init_package(location.file.index);
                const auto& pkg = packages_[location.file.index];
                if (!pkg.direct) {
                    return 0;
                }
                const auto found =
                    pkg.entries.find(PackageKey{static_cast<std::uint64_t>(location.id), location.language});
                return found != pkg.entries.end() ? found->second.offset : 0;
            }
            case FileKind::Media: return 0;
        }
    } catch (...) {
        return 0;
    }
    return 0;
}

}  // namespace wq
