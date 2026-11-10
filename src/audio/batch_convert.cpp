#include "audio/batch_convert.h"

#include "audio/replacement.h"
#include "core/files.h"
#include "core/parallel.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <mutex>
#include <stdexcept>

namespace wq::audio {
namespace {

namespace fs = std::filesystem;

fs::path with_format(fs::path path, SoundFormat format) {
    return path.replace_extension(std::string(".") + std::string(extension(format)));
}

bool same_file(const fs::path& a, const fs::path& b) {
    std::error_code error;
    return fs::exists(b, error) && fs::equivalent(a, b, error);
}

}  // namespace

// Into a temporary file first: a failed write leaves no broken target.
void write_whole_file(const fs::path& file, std::span<const std::uint8_t> data) {
    fs::path temporary = file;
    temporary += ".part";
    write_bytes(temporary, data);
    fs::rename(temporary, file);
}

bool is_sound_file(const fs::path& path) {
    return is_replacement_file(path);
}

std::vector<ConvertJob> plan_folder(const fs::path& input, const fs::path& output, SoundFormat format,
                                    bool recursive) {
    std::vector<ConvertJob> jobs;
    const auto add = [&](const fs::directory_entry& entry) {
        if (entry.is_regular_file() && is_sound_file(entry.path())) {
            jobs.push_back({entry.path(), with_format(output / entry.path().lexically_relative(input), format)});
        }
    };
    if (recursive) {
        for (const auto& entry : fs::recursive_directory_iterator(input)) {
            add(entry);
        }
    } else {
        for (const auto& entry : fs::directory_iterator(input)) {
            add(entry);
        }
    }
    std::ranges::sort(jobs, {}, &ConvertJob::source);
    return jobs;
}

std::vector<ConvertJob> plan_inputs(std::span<const fs::path> inputs, const fs::path& output, SoundFormat format,
                                    bool recursive) {
    if (inputs.size() == 1 && fs::is_directory(inputs.front())) {
        return plan_folder(inputs.front(), output, format, recursive);
    }
    std::vector<ConvertJob> jobs;
    for (const auto& input : inputs) {
        if (fs::is_directory(input)) {
            const auto name = input.filename().empty() ? input.parent_path().filename() : input.filename();
            auto folder = plan_folder(input, output / name, format, recursive);
            jobs.insert(jobs.end(), std::make_move_iterator(folder.begin()), std::make_move_iterator(folder.end()));
        } else {
            jobs.push_back({input, with_format(output / input.filename(), format)});
        }
    }
    return jobs;
}

ConvertReport convert_files(std::span<const ConvertJob> jobs, const EncodeSettings& settings, bool overwrite,
                            const ConvertProgress& progress, std::stop_token stop) {
    validate(settings);
    ConvertReport report;
    std::mutex mutex;
    std::size_t done = 0;
    const auto finish = [&](auto&& record) {
        const std::lock_guard lock(mutex);
        record();
        ++done;
        if (progress) {
            progress(done, jobs.size());
        }
    };

    parallel_for(
        jobs.size(),
        [&](std::size_t i) {
            const ConvertJob& job = jobs[i];
            if (same_file(job.source, job.target)) {
                finish([&] { report.failures.push_back({job.source, "the target is the source file itself"}); });
                return;
            }
            std::error_code error;
            if (!overwrite && fs::exists(job.target, error)) {
                finish([&] { ++report.skipped; });
                return;
            }
            try {
                const auto data =
                    transcode(read_bytes(job.source), wwiser::path_to_utf8(job.source.filename()), settings);
                write_whole_file(job.target, data);
                finish([&] { ++report.converted; });
            } catch (const std::exception& e) {
                finish([&] { report.failures.push_back({job.source, e.what()}); });
            }
        },
        stop);

    report.cancelled = stop.stop_requested() && done < jobs.size();
    std::ranges::sort(report.failures, {}, &ConvertFailure::source);
    return report;
}

}  // namespace wq::audio
