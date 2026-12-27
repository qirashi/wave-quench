#include "core/xorpad_apply.h"

#include "core/files.h"
#include "core/loader.h"
#include "core/parallel.h"
#include "core/strings.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <unordered_set>

namespace wq {
namespace {

namespace fs = std::filesystem;

constexpr std::size_t kMinKeySize = 12;
constexpr std::size_t kHeaderPrefixSize = 8;
constexpr std::size_t kMinHeaderReadSize = 24;
constexpr std::size_t kCopyChunkSize = 64 * 1024;
constexpr std::uint32_t kVersionHighMask = 0x0FFFF000u;
constexpr std::uint32_t kVersionLowMask = 0x0000FFFFu;

std::uint32_t u32_at(std::span<const std::uint8_t> bytes, std::size_t offset, bool big_endian) noexcept {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t shift = big_endian ? (3 - i) * 8 : i * 8;
        value |= std::uint32_t{bytes[offset + i]} << shift;
    }
    return value;
}

bool is_plain_version(std::uint32_t version) noexcept {
    return (version & kVersionHighMask) == 0 && (version & kVersionLowMask) != 0;
}

const char* key_error_message(XorpadKeyError error) noexcept {
    switch (error) {
        case XorpadKeyError::None: return "ok";
        case XorpadKeyError::Empty: return "xorpad key is empty";
        case XorpadKeyError::TooShort: return "xorpad key must be at least 12 bytes";
        case XorpadKeyError::NonZeroPrefix: return "xorpad bytes 0..7 must be zero";
        case XorpadKeyError::ZeroVersionMask: return "xorpad version mask is zero";
    }
    return "invalid xorpad key";
}

bool same_path(const fs::path& a, const fs::path& b) {
    std::error_code error;
    if (fs::exists(a, error) && !error && fs::exists(b, error) && !error) {
        const bool equivalent = fs::equivalent(a, b, error);
        if (!error) {
            return equivalent;
        }
    }
    return file_key(a) == file_key(b);
}

bool same_component(const fs::path& a, const fs::path& b) {
#ifdef _WIN32
    return lowercase(wwiser::path_to_utf8(a)) == lowercase(wwiser::path_to_utf8(b));
#else
    return a == b;
#endif
}

fs::path common_parent_dir(std::span<const fs::path> files) {
    if (files.empty()) {
        return {};
    }
    std::vector<fs::path> common;
    for (const auto& part : files.front().parent_path().lexically_normal()) {
        common.push_back(part);
    }
    for (std::size_t i = 1; i < files.size() && !common.empty(); ++i) {
        std::size_t matched = 0;
        for (const auto& part : files[i].parent_path().lexically_normal()) {
            if (matched >= common.size() || !same_component(common[matched], part)) {
                break;
            }
            ++matched;
        }
        common.resize(matched);
    }
    fs::path result;
    for (const auto& part : common) {
        result /= part;
    }
    return result;
}

bool has_filename_collision(std::span<const fs::path> files) {
    std::unordered_set<std::string> names;
    names.reserve(files.size());
    for (const auto& file : files) {
        if (!names.insert(file_key(file.filename())).second) {
            return true;
        }
    }
    return false;
}

XorpadFileResult fail(const XorpadJob& job, XorpadFailureKind kind, std::string detail = {}) {
    return {job.source, job.destination, XorpadOutcome::Failed, kind, std::move(detail)};
}

void write_in_place(const fs::path& file, std::span<const std::uint8_t> header, bool create_backup) {
    if (create_backup) {
        fs::path backup = file;
        backup += ".bak";
        std::error_code ec;
        if (!fs::exists(backup, ec)) {
            fs::copy_file(file, backup);
        }
    }
    std::fstream stream(file, std::ios::in | std::ios::out | std::ios::binary);
    if (!stream) {
        throw std::runtime_error("can't open " + wwiser::path_to_utf8(file) + " for writing");
    }
    stream.seekp(0);
    stream.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
    stream.close();
    if (!stream) {
        throw std::runtime_error("can't write " + wwiser::path_to_utf8(file));
    }
}

void write_copy(const fs::path& source, const fs::path& destination, std::span<const std::uint8_t> header) {
    if (destination.has_parent_path()) {
        fs::create_directories(destination.parent_path());
    }
    const fs::path part = unique_part_path(destination);
    try {
        std::ifstream in(source, std::ios::binary);
        if (!in) {
            throw std::runtime_error("can't open " + wwiser::path_to_utf8(source));
        }
        in.seekg(static_cast<std::streamoff>(header.size()));
        if (!in) {
            throw std::runtime_error("can't seek " + wwiser::path_to_utf8(source));
        }

        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("can't create " + wwiser::path_to_utf8(part));
        }
        out.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));

        std::array<char, kCopyChunkSize> buffer{};
        while (in && out) {
            in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
            const std::streamsize count = in.gcount();
            if (count > 0) {
                out.write(buffer.data(), count);
            }
        }
        const bool read_ok = in.eof() || !in.bad();
        in.close();
        out.close();
        if (!read_ok || !out) {
            throw std::runtime_error("can't copy to " + wwiser::path_to_utf8(destination));
        }
        fs::rename(part, destination);
    } catch (...) {
        std::error_code ignored;
        fs::remove(part, ignored);
        throw;
    }
}

XorpadFileResult process_one(const XorpadJob& job, std::span<const std::uint8_t> key,
                             const XorpadApplyOptions& options) {
    std::error_code ec;
    const auto file_size = fs::file_size(job.source, ec);
    if (ec) {
        return fail(job, XorpadFailureKind::IoError, ec.message());
    }
    if (file_size < kMinKeySize) {
        return fail(job, XorpadFailureKind::TooShort);
    }

    const std::size_t read_len = static_cast<std::size_t>(
        std::min<std::uintmax_t>(file_size, std::max<std::size_t>(kMinHeaderReadSize, key.size())));
    std::vector<std::uint8_t> header(read_len);
    {
        std::ifstream in(job.source, std::ios::binary);
        if (!in) {
            return fail(job, XorpadFailureKind::IoError, "can't open " + wwiser::path_to_utf8(job.source));
        }
        in.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));
        if (!in) {
            return fail(job, XorpadFailureKind::IoError, "can't read " + wwiser::path_to_utf8(job.source));
        }
    }

    if (header[0] != 'B' || header[1] != 'K' || header[2] != 'H' || header[3] != 'D') {
        return fail(job, XorpadFailureKind::NotABank);
    }

    const std::uint32_t le_size = u32_at(header, 4, false);
    const std::uint32_t be_size = u32_at(header, 4, true);
    const bool big_endian = le_size > be_size;
    const std::uint32_t bkhd_size = big_endian ? be_size : le_size;
    if (bkhd_size < 4 || kHeaderPrefixSize + static_cast<std::uint64_t>(bkhd_size) > file_size) {
        return fail(job, XorpadFailureKind::NotABank);
    }

    const std::uint32_t raw_ver = u32_at(header, 8, big_endian);
    const std::uint32_t key_ver = u32_at(key, 8, big_endian);
    if ((key_ver & kVersionHighMask) == 0) {
        return fail(job, XorpadFailureKind::DifferentKey);
    }

    const bool raw_plain = is_plain_version(raw_ver);
    const bool xored_plain = is_plain_version(raw_ver ^ key_ver);

    if (options.action == XorpadAction::Encrypt) {
        if (!raw_plain && xored_plain) {
            return {job.source, job.destination, XorpadOutcome::Skipped, XorpadFailureKind::None, {}};
        }
        if (!(raw_plain && !xored_plain)) {
            return fail(job, XorpadFailureKind::DifferentKey);
        }
    } else {
        if (raw_plain) {
            return {job.source, job.destination, XorpadOutcome::Skipped, XorpadFailureKind::None, {}};
        }
        if (!xored_plain) {
            return fail(job, XorpadFailureKind::DifferentKey);
        }
    }

    const std::size_t xor_len = std::min<std::size_t>({
        key.size(),
        read_len,
        kHeaderPrefixSize + static_cast<std::size_t>(bkhd_size),
    });
    for (std::size_t i = kHeaderPrefixSize; i < xor_len; ++i) {
        header[i] ^= key[i];
    }

    try {
        const std::span<const std::uint8_t> patched(header.data(), xor_len);
        if (same_path(job.source, job.destination)) {
            write_in_place(job.source, patched, options.create_backup);
        } else {
            write_copy(job.source, job.destination, patched);
        }
        return {job.source, job.destination, XorpadOutcome::Processed, XorpadFailureKind::None, {}};
    } catch (const std::exception& e) {
        return fail(job, XorpadFailureKind::IoError, e.what());
    }
}

}  // namespace

XorpadKeyError validate_xorpad(std::span<const std::uint8_t> key) noexcept {
    if (key.empty()) {
        return XorpadKeyError::Empty;
    }
    if (key.size() < kMinKeySize) {
        return XorpadKeyError::TooShort;
    }
    for (std::size_t i = 0; i < kHeaderPrefixSize; ++i) {
        if (key[i] != 0) {
            return XorpadKeyError::NonZeroPrefix;
        }
    }
    if ((u32_at(key, 8, false) & kVersionHighMask) == 0 && (u32_at(key, 8, true) & kVersionHighMask) == 0) {
        return XorpadKeyError::ZeroVersionMask;
    }
    return XorpadKeyError::None;
}

bool is_bank_file(const fs::path& path) {
    return lowercase(wwiser::path_to_utf8(path.extension())) == ".bnk";
}

std::vector<XorpadJob> plan_xorpad_files(std::span<const fs::path> files, const fs::path& output_folder) {
    std::vector<fs::path> unique;
    std::unordered_set<std::string> seen;
    unique.reserve(files.size());
    for (const auto& file : files) {
        if (file.empty()) {
            continue;
        }
        if (seen.insert(file_key(file)).second) {
            unique.push_back(file);
        }
    }

    std::vector<XorpadJob> jobs;
    jobs.reserve(unique.size());
    if (output_folder.empty()) {
        for (const auto& file : unique) {
            jobs.push_back({file, file});
        }
        return jobs;
    }

    const bool use_relative = has_filename_collision(unique);
    const fs::path common = use_relative ? common_parent_dir(unique) : fs::path{};
    for (const auto& file : unique) {
        if (use_relative && !common.empty()) {
            const auto rel = file.lexically_normal().lexically_relative(common);
            if (!rel.empty() && *rel.begin() != "..") {
                jobs.push_back({file, output_folder / rel});
                continue;
            }
        }
        jobs.push_back({file, output_folder / file.filename()});
    }
    return jobs;
}

std::vector<XorpadJob> plan_xorpad_folder(const fs::path& folder, bool recursive, const fs::path& output_folder) {
    std::vector<fs::path> files;
    const auto add = [&](const fs::directory_entry& entry) {
        std::error_code ec;
        if (entry.is_regular_file(ec) && !ec && is_bank_file(entry.path())) {
            files.push_back(entry.path());
        }
    };
    if (recursive) {
        for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied), end; it != end;
             ++it) {
            std::error_code ec;
            if (it->is_symlink(ec) && !ec) {
                it.disable_recursion_pending();
            }
            add(*it);
        }
    } else {
        for (const auto& entry : fs::directory_iterator(folder, fs::directory_options::skip_permission_denied)) {
            add(entry);
        }
    }
    std::ranges::sort(files);

    std::vector<XorpadJob> jobs;
    jobs.reserve(files.size());
    for (const auto& file : files) {
        jobs.push_back({file, output_folder.empty() ? file : output_folder / file.lexically_relative(folder)});
    }
    return jobs;
}

std::vector<XorpadJob> plan_xorpad_inputs(std::span<const fs::path> inputs, bool recursive,
                                          const fs::path& output_folder) {
    if (inputs.empty()) {
        return {};
    }
    const auto is_dir = [](const fs::path& path) {
        std::error_code ec;
        return fs::is_directory(path, ec) && !ec;
    };
    if (inputs.size() == 1 && is_dir(inputs.front())) {
        return plan_xorpad_folder(inputs.front(), recursive, output_folder);
    }

    bool any_dir = false;
    for (const auto& input : inputs) {
        if (is_dir(input)) {
            any_dir = true;
            break;
        }
    }
    if (!any_dir) {
        return plan_xorpad_files(inputs, output_folder);
    }

    std::vector<XorpadJob> jobs;
    std::vector<fs::path> loose;
    std::unordered_set<std::string> seen;
    const auto append_unique = [&](const XorpadJob& job) {
        if (seen.insert(file_key(job.source)).second) {
            jobs.push_back(job);
        }
    };

    for (const auto& input : inputs) {
        if (is_dir(input)) {
            fs::path target;
            if (!output_folder.empty()) {
                const auto name = input.filename().empty() ? input.parent_path().filename() : input.filename();
                target = output_folder / name;
            }
            for (const auto& job : plan_xorpad_folder(input, recursive, target)) {
                append_unique(job);
            }
        } else {
            loose.push_back(input);
        }
    }
    for (const auto& job : plan_xorpad_files(loose, output_folder)) {
        append_unique(job);
    }
    return jobs;
}

XorpadReport apply_xorpad(std::span<const XorpadJob> jobs, std::span<const std::uint8_t> key,
                          const XorpadApplyOptions& options, const XorpadProgress& progress, std::stop_token stop) {
    const auto key_error = validate_xorpad(key);
    if (key_error != XorpadKeyError::None) {
        throw std::invalid_argument(key_error_message(key_error));
    }

    XorpadReport report;
    std::mutex mutex;
    std::size_t done = 0;
    const auto record = [&](const XorpadFileResult& result) {
        const std::lock_guard lock(mutex);
        switch (result.outcome) {
            case XorpadOutcome::Processed: ++report.processed; break;
            case XorpadOutcome::Skipped: ++report.skipped; break;
            case XorpadOutcome::Failed: report.failures.push_back(result); break;
        }
        ++done;
        if (progress) {
            progress(done, jobs.size());
        }
    };

    parallel_for(jobs.size(), [&](std::size_t i) { record(process_one(jobs[i], key, options)); }, stop);

    report.cancelled = stop.stop_requested() && done < jobs.size();
    std::ranges::sort(report.failures, {}, &XorpadFileResult::source);
    return report;
}

}  // namespace wq
