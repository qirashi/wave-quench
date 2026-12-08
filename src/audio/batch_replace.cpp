#include "audio/batch_replace.h"

#include "audio/replacement.h"
#include "core/files.h"
#include "core/parallel.h"

#include <algorithm>
#include <exception>
#include <mutex>

namespace wq::audio {
namespace {

namespace fs = std::filesystem;

}  // namespace

std::vector<fs::path> replacement_files(const fs::path& folder, bool recursive) {
    std::vector<fs::path> files;
    const auto add = [&files](const fs::directory_entry& entry) {
        if (entry.is_regular_file() && is_replacement_file(entry.path())) {
            files.push_back(entry.path());
        }
    };
    if (recursive) {
        for (const auto& entry : fs::recursive_directory_iterator(folder)) {
            add(entry);
        }
    } else {
        for (const auto& entry : fs::directory_iterator(folder)) {
            add(entry);
        }
    }
    std::ranges::sort(files);
    return files;
}

PreparedReplacements prepare_replacements(const Workspace& workspace, std::span<const ReplaceJob> jobs,
                                          const ConvertProgress& progress, std::stop_token stop) {
    std::vector<std::optional<MediaReplacement>> results(jobs.size());
    PreparedReplacements prepared;
    std::mutex workspace_mutex;  // the workspace isn't thread-safe
    std::mutex report_mutex;
    std::size_t done = 0;
    const auto finish = [&](auto&& record) {
        const std::lock_guard lock(report_mutex);
        record();
        ++done;
        if (progress) {
            progress(done, jobs.size());
        }
    };

    parallel_for(
        jobs.size(),
        [&](std::size_t i) {
            const ReplaceJob& job = jobs[i];
            try {
                auto file = read_bytes(job.file);
                std::vector<std::uint8_t> original;
                if (!is_wem_file(job.file)) {
                    const std::lock_guard lock(workspace_mutex);
                    original = original_wem(workspace, job.id, job.scope);
                }
                auto wem = encode_replacement(original, std::move(file), job.file);
                results[i] = MediaReplacement{job.id, std::move(wem), job.file, job.scope};
                finish([] {});
            } catch (const std::exception& e) {
                finish([&] { prepared.failures.push_back({job.file, job.id, e.what()}); });
            }
        },
        stop);

    for (auto& result : results) {
        if (result) {
            prepared.ready.push_back(std::move(*result));
        }
    }
    prepared.cancelled = stop.stop_requested() && done < jobs.size();
    std::ranges::sort(prepared.failures, {}, &ReplaceFailure::file);
    return prepared;
}

}  // namespace wq::audio
