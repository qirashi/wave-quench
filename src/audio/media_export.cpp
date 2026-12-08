#include "audio/media_export.h"

#include "audio/decoder.h"
#include "core/files.h"
#include "core/media.h"
#include "core/media_names.h"
#include "core/parallel.h"

#include <wwiser/bank_edit.h>

#include <algorithm>
#include <format>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_set>

namespace wq::audio {
namespace {

namespace fs = std::filesystem;

using LocationKey = std::tuple<FileKind, std::size_t, std::int64_t, std::uint32_t>;

LocationKey key(const MediaLocation& location) {
    return {location.file.kind, location.file.index, location.id, location.language};
}

// The folder of a package's copies: its name, then the language unless it's
// the shared one.
fs::path package_folder(const Workspace& workspace, const MediaLocation& location) {
    fs::path folder = workspace.packages().at(location.file.index).input.file.stem();
    const auto language = workspace.language_name(location.file, location.language);
    if (location.language != 0 && language != "sfx") {
        folder /= fs::path(std::u8string(language.begin(), language.end()));
    }
    return folder;
}

fs::path target_path(const MediaExportOptions& options, const MediaJob& job,
                     const std::unordered_map<std::int64_t, std::string>& names) {
    const auto name = names.find(job.id);
    const auto stem = media_file_stem(job.id, name != names.end() ? std::string_view(name->second) : "");
    const auto ext = options.encode ? std::string(extension(options.encode->format)) : std::string("wem");
    return options.folder / job.folder / fs::path(std::u8string(stem.begin(), stem.end()) + u8"." +
                                                  std::u8string(ext.begin(), ext.end()));
}

}  // namespace

std::vector<MediaJob> bank_media_jobs(const Workspace& workspace, std::span<const wwiser::Root* const> banks) {
    std::vector<MediaJob> jobs;
    for (const auto* bank : banks) {
        const auto index = workspace.bank_index(*bank);
        if (!index) {
            continue;
        }
        const fs::path folder = workspace.banks()[*index].input.file.stem();
        std::unordered_set<std::int64_t> seen;
        for (const auto& entry : wwiser::bank_media(*bank)) {
            if (seen.insert(entry.id).second) {
                jobs.push_back({folder, entry.id, std::nullopt});
            }
        }
        for (const auto id : streamed_media(*bank)) {
            if (seen.insert(id).second) {
                jobs.push_back({folder, id, std::nullopt});
            }
        }
    }
    return jobs;
}

std::vector<MediaJob> all_media_jobs(const Workspace& workspace) {
    auto jobs = bank_media_jobs(workspace, workspace.roots());
    std::set<LocationKey> taken;
    for (const auto& job : jobs) {
        if (const auto copy = workspace.preferred_copy(job.id)) {
            taken.insert(key(*copy));
        }
    }
    for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
        for (const auto& location : workspace.file_media({FileKind::Package, i})) {
            if (!taken.contains(key(location))) {
                jobs.push_back({package_folder(workspace, location), location.id, location});
            }
        }
    }
    for (std::size_t i = 0; i < workspace.media_files().size(); ++i) {
        for (const auto& location : workspace.file_media({FileKind::Media, i})) {
            if (!taken.contains(key(location))) {
                jobs.push_back({{}, location.id, location});
            }
        }
    }
    return jobs;
}

std::vector<MediaJob> id_media_jobs(std::span<const std::int64_t> ids) {
    std::vector<MediaJob> jobs;
    for (const auto id : ids) {
        jobs.push_back({{}, id, std::nullopt});
    }
    return jobs;
}

std::vector<std::uint8_t> transcode_media(std::vector<std::uint8_t> bytes, std::int64_t id, EncodeSettings settings) {
    const auto pcm = decode_sound(std::move(bytes), std::format("{}.wem", id));
    if (settings.format == SoundFormat::Mp3 && settings.channels == 0 && pcm.channels > 2) {
        settings.channels = 2;
    }
    return encode_sound(pcm, settings);
}

MediaExportReport export_media(const Workspace& workspace, std::span<const MediaJob> jobs,
                               const MediaExportOptions& options, const ConvertProgress& progress,
                               std::stop_token stop) {
    if (options.encode) {
        validate(*options.encode);
    }
    const auto names = options.naming == MediaNaming::Readable ? media_names(workspace)
                                                               : std::unordered_map<std::int64_t, std::string>{};
    MediaExportReport report;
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
            const MediaJob& job = jobs[i];
            try {
                std::optional<MediaLocation> copy;
                std::vector<std::uint8_t> bytes;
                {
                    const std::lock_guard lock(workspace_mutex);
                    copy = job.location ? job.location : workspace.preferred_copy(job.id);
                    if (copy) {
                        bytes = workspace.media_bytes(*copy);
                    }
                }
                if (!copy) {
                    finish([&] { ++report.missing; });
                    return;
                }
                const auto data =
                    options.encode ? transcode_media(std::move(bytes), job.id, *options.encode) : std::move(bytes);
                write_bytes(target_path(options, job, names), data);
                finish([&] {
                    ++report.written;
                    report.partial += copy->prefetch ? 1 : 0;
                });
            } catch (const std::exception& e) {
                finish([&] { report.failures.push_back({job.id, e.what()}); });
            }
        },
        stop);

    report.cancelled = stop.stop_requested() && done < jobs.size();
    std::ranges::sort(report.failures, {}, &MediaFailure::id);
    return report;
}

}  // namespace wq::audio
