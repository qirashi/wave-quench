#include "core/zip_archive.h"
#include "core/files.h"

#include <wwiser/parser.h>

#include <miniz.h>

#include <cstdio>
#include <format>
#include <limits>
#include <stdexcept>
#include <string>
#include <system_error>

namespace wq {
namespace {

struct FileCloser {
    void operator()(std::FILE* file) const noexcept { std::fclose(file); }
};
using FileHandle = std::unique_ptr<std::FILE, FileCloser>;

// Any path, not only the ones of the ANSI code page.
FileHandle open_file(const std::filesystem::path& file, bool write) {
#ifdef _WIN32
    std::FILE* handle = nullptr;
    _wfopen_s(&handle, file.c_str(), write ? L"wb" : L"rb");
#else
    std::FILE* handle = std::fopen(file.c_str(), write ? "wb" : "rb");
#endif
    if (!handle) {
        throw std::runtime_error(std::format("can't open {}", wwiser::path_to_utf8(file)));
    }
    return FileHandle(handle);
}

std::string error_text(mz_zip_archive& zip) {
    return mz_zip_get_error_string(mz_zip_get_last_error(&zip));
}

}  // namespace

struct ZipWriter::State {
    std::filesystem::path file;
    std::filesystem::path part;
    FileHandle handle;
    mz_zip_archive zip{};
    bool open = false;
    bool finished = false;

    ~State() {
        if (open) {
            mz_zip_writer_end(&zip);
        }
        handle.reset();
        if (!finished && !part.empty()) {
            std::error_code ignored;  // the .part of a failed write: nothing to keep
            std::filesystem::remove(part, ignored);
        }
    }

    [[noreturn]] void fail(std::string_view what) {
        throw std::runtime_error(std::format("{}: {}: {}", wwiser::path_to_utf8(file), what, error_text(zip)));
    }
};

ZipWriter::ZipWriter(const std::filesystem::path& file) : state_(std::make_unique<State>()) {
    state_->file = file;
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path());
    }
    state_->part = unique_part_path(file);
    state_->handle = open_file(state_->part, true);
    if (!mz_zip_writer_init_cfile(&state_->zip, state_->handle.get(), 0)) {
        state_->fail("can't start the archive");
    }
    state_->open = true;
}

ZipWriter::~ZipWriter() = default;

void ZipWriter::add(std::string_view name, std::span<const std::uint8_t> bytes, bool compress) {
    const std::string entry(name);
    const mz_uint level = compress ? MZ_DEFAULT_LEVEL : MZ_NO_COMPRESSION;
    if (!mz_zip_writer_add_mem(&state_->zip, entry.c_str(), bytes.data(), bytes.size(), level)) {
        state_->fail(std::format("can't add {}", entry));
    }
}

void ZipWriter::finish() {
    if (!mz_zip_writer_finalize_archive(&state_->zip)) {
        state_->fail("can't finish the archive");
    }
    mz_zip_writer_end(&state_->zip);
    state_->open = false;
    const bool closed = std::fclose(state_->handle.release()) == 0;
    if (!closed) {
        throw std::runtime_error(std::format("{}: can't write", wwiser::path_to_utf8(state_->file)));
    }
    std::filesystem::rename(state_->part, state_->file);
    state_->finished = true;
}

struct ZipReader::State {
    std::filesystem::path file;
    FileHandle handle;
    mutable mz_zip_archive zip{};
    bool open = false;

    ~State() {
        if (open) {
            mz_zip_reader_end(&zip);
        }
    }

    [[noreturn]] void fail(std::string_view what) const {
        throw std::runtime_error(std::format("{}: {}: {}", wwiser::path_to_utf8(file), what, error_text(zip)));
    }
};

ZipReader::ZipReader(const std::filesystem::path& file) : state_(std::make_unique<State>()) {
    state_->file = file;
    state_->handle = open_file(file, false);
    if (!mz_zip_reader_init_cfile(&state_->zip, state_->handle.get(), 0, 0)) {
        state_->fail("not a zip archive");
    }
    state_->open = true;
}

ZipReader::~ZipReader() = default;

bool ZipReader::contains(std::string_view name) const {
    const std::string entry(name);
    return mz_zip_reader_locate_file(&state_->zip, entry.c_str(), nullptr, 0) >= 0;
}

std::vector<std::uint8_t> ZipReader::read(std::string_view name) const {
    const std::string entry(name);
    const int index = mz_zip_reader_locate_file(&state_->zip, entry.c_str(), nullptr, 0);
    if (index < 0) {
        throw std::runtime_error(std::format("{}: no {}", wwiser::path_to_utf8(state_->file), entry));
    }
    mz_zip_archive_file_stat stat{};
    if (!mz_zip_reader_file_stat(&state_->zip, static_cast<mz_uint>(index), &stat) ||
        stat.m_uncomp_size > std::numeric_limits<std::size_t>::max()) {
        state_->fail(std::format("can't read {}", entry));
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(stat.m_uncomp_size));
    if (!mz_zip_reader_extract_to_mem(&state_->zip, static_cast<mz_uint>(index), bytes.data(), bytes.size(), 0)) {
        state_->fail(std::format("can't read {}", entry));
    }
    return bytes;
}

}  // namespace wq
