#include "core/files.h"

#include <wwiser/parser.h>

#include <atomic>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <process.h>
#include <windows.h>
#else
#include <cerrno>
#include <unistd.h>
#endif

namespace wq {

std::vector<std::uint8_t> read_bytes(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error("can't open " + wwiser::path_to_utf8(file));
    }
    const std::streampos end = in.tellg();
    if (end >= 0) {
        in.seekg(0);
        std::vector<std::uint8_t> data(static_cast<std::size_t>(end));
        if (!data.empty()) {
            in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
            if (!in) {
                throw std::runtime_error("can't read " + wwiser::path_to_utf8(file));
            }
        }
        return data;
    }
    in.clear();
    in.seekg(0);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::filesystem::path unique_part_path(const std::filesystem::path& file) {
    static std::atomic<std::uint64_t> counter{0};
#ifdef _WIN32
    const auto pid = static_cast<std::uint64_t>(_getpid());
#else
    const auto pid = static_cast<std::uint64_t>(getpid());
#endif
    for (;;) {
        auto candidate = file;
        candidate += std::format(".{}.{}.part", pid, ++counter);
        std::error_code error;
        if (!std::filesystem::exists(candidate, error)) {
            return candidate;
        }
    }
}

void write_bytes(const std::filesystem::path& file, std::span<const std::uint8_t> data) {
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path());
    }
    const std::filesystem::path part = unique_part_path(file);
    try {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out) {
            throw std::runtime_error("can't write " + wwiser::path_to_utf8(file));
        }
        std::filesystem::rename(part, file);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(part, ignored);
        throw;
    }
}

bool write_bytes_exclusive(const std::filesystem::path& file, std::span<const std::uint8_t> data) {
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path());
    }
    const std::filesystem::path part = unique_part_path(file);
    try {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out) {
            throw std::runtime_error("can't write " + wwiser::path_to_utf8(file));
        }
#ifdef _WIN32
        if (!MoveFileExW(part.c_str(), file.c_str(), 0)) {
            const DWORD err = GetLastError();
            if (err == ERROR_ALREADY_EXISTS || err == ERROR_FILE_EXISTS) {
                std::error_code ignored;
                std::filesystem::remove(part, ignored);
                return false;
            }
            throw std::runtime_error("can't write " + wwiser::path_to_utf8(file));
        }
        return true;
#else
        if (::link(part.c_str(), file.c_str()) != 0) {
            if (errno == EEXIST) {
                std::error_code ignored;
                std::filesystem::remove(part, ignored);
                return false;
            }
            throw std::runtime_error("can't write " + wwiser::path_to_utf8(file));
        }
        ::unlink(part.c_str());
        return true;
#endif
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(part, ignored);
        throw;
    }
}

}  // namespace wq
