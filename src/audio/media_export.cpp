#include "audio/media_export.h"

#include "audio/decoder.h"
#include "core/files.h"
#include "core/loader.h"
#include "core/media.h"
#include "core/media_names.h"
#include "core/media_reader.h"
#include "core/parallel.h"
#include "core/strings.h"

#include <wwiser/bank_edit.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <mutex>
#include <numeric>
#include <set>
#include <thread>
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
    const auto stem = options.naming == MediaNaming::Readable
                          ? media_file_stem(job.id, name != names.end() ? std::string_view(name->second) : "")
                          : std::to_string(job.id);
    const auto ext = options.encode ? std::string(extension(options.encode->format)) : std::string("wem");
    return options.folder / job.folder / wwiser::utf8_to_path(stem + "." + ext);
}

fs::path source_target_path(const Workspace& workspace, const MediaExportOptions& options, const MediaJob& job,
                            const MediaLocation& copy,
                            const std::unordered_map<std::int64_t, std::string>& fallback_names) {
    const std::uint32_t lang_id = workspace.copy_language(copy);
    const std::string lang = lang_id == 0 ? std::string("SFX") : workspace.voice_language_name(lang_id);
    const fs::path source = source_file_path(workspace.names(), job.id, lang);
    if (source.empty()) {
        return target_path(options, job, fallback_names);
    }
    const bool is_sfx = lang.empty() || lowercase(lang) == "sfx";
    const fs::path base = is_sfx ? fs::path{} : wwiser::utf8_to_path(safe_file_name(lang));
    const fs::path folder = base / source.parent_path();
    const std::string stem = options.naming == MediaNaming::Readable
                                 ? media_file_stem(job.id, wwiser::path_to_utf8(source.filename()))
                                 : std::to_string(job.id);
    const auto ext = options.encode ? std::string(extension(options.encode->format)) : std::string("wem");
    return options.folder / folder / wwiser::utf8_to_path(stem + "." + ext);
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
        const auto prefetched = prefetched_media(*bank);
        const auto bank_lang = workspace.bank_language(*bank);
        const auto pick_streamed = [&](std::int64_t id) -> std::optional<MediaLocation> {
            std::optional<MediaLocation> sfx;
            std::optional<MediaLocation> voiced;
            std::optional<MediaLocation> fallback;
            for (const auto& copy : workspace.locate_media(id)) {
                if (copy.file.kind == FileKind::Bank || copy.prefetch) {
                    continue;
                }
                const auto lang = workspace.copy_language(copy);
                if (lang == bank_lang) {
                    return copy;
                }
                if (lang == 0 && !sfx) {
                    sfx = copy;
                }
                if (workspace.in_voice_language(copy) && !voiced) {
                    voiced = copy;
                }
                if (!fallback) {
                    fallback = copy;
                }
            }
            if (sfx) {
                return sfx;
            }
            if (voiced) {
                return voiced;
            }
            return fallback;
        };
        std::unordered_set<std::int64_t> seen;
        for (const auto& entry : wwiser::bank_media(*bank)) {
            if (seen.insert(entry.id).second) {
                MediaLocation own{{FileKind::Bank, *index}, entry.id, 0, entry.size, prefetched.contains(entry.id)};
                jobs.push_back({folder, entry.id, own.prefetch ? pick_streamed(entry.id).value_or(own) : own});
            }
        }
        for (const auto id : streamed_media(*bank)) {
            if (seen.insert(id).second) {
                jobs.push_back({folder, id, pick_streamed(id)});
            }
        }
    }
    return jobs;
}

std::vector<MediaJob> all_media_jobs(const Workspace& workspace) {
    auto jobs = bank_media_jobs(workspace, workspace.roots());
    std::set<LocationKey> taken;
    for (const auto& job : jobs) {
        if (const auto copy = job.location ? job.location : workspace.preferred_copy(job.id)) {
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
    struct ResolvedJob {
        std::int64_t id = 0;
        std::optional<MediaLocation> copy;
        fs::path target;
    };
    std::vector<ResolvedJob> resolved;
    resolved.reserve(jobs.size());
    std::unordered_set<std::string> seen_targets;
    if (options.source_subfolders) {
        seen_targets.reserve(jobs.size());
    }
    std::size_t skipped_duplicates = 0;
    for (const MediaJob& job : jobs) {
        const auto copy = job.location ? job.location : workspace.preferred_copy(job.id);
        if (!copy) {
            resolved.push_back({job.id, std::nullopt, {}});
            continue;
        }
        fs::path target = options.source_subfolders ? source_target_path(workspace, options, job, *copy, names)
                                                    : target_path(options, job, names);
        if (options.source_subfolders && !seen_targets.insert(file_key(target)).second) {
            ++skipped_duplicates;
            continue;
        }
        resolved.push_back({job.id, copy, std::move(target)});
    }

    MediaExportReport report;
    const MediaReader media(workspace);
    std::vector<std::size_t> order(resolved.size());
    std::iota(order.begin(), order.end(), 0);
    std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
        const auto& ca = resolved[a].copy;
        const auto& cb = resolved[b].copy;
        if (!ca || !cb) {
            return static_cast<bool>(ca) > static_cast<bool>(cb);
        }
        return std::tuple(ca->file.kind, ca->file.index, media.sort_offset(*ca)) <
               std::tuple(cb->file.kind, cb->file.index, media.sort_offset(*cb));
    });

    std::mutex report_mutex;
    std::atomic<std::size_t> next{0};
    std::size_t done = skipped_duplicates;
    const auto finish = [&](auto&& record) {
        const std::lock_guard lock(report_mutex);
        record();
        ++done;
        if (progress) {
            progress(done, jobs.size());
        }
    };

    const std::size_t thread_count =
        std::min<std::size_t>(order.size(), std::max(1u, std::thread::hardware_concurrency()));
    std::vector<std::jthread> workers;
    workers.reserve(thread_count);
    for (std::size_t t = 0; t < thread_count; ++t) {
        workers.emplace_back([&] {
            MediaReader::StreamCache cache;
            for (;;) {
                if (stop.stop_requested()) {
                    return;
                }
                const std::size_t pos = next.fetch_add(1, std::memory_order_relaxed);
                if (pos >= order.size()) {
                    return;
                }
                const ResolvedJob& job = resolved[order[pos]];
                try {
                    if (!job.copy) {
                        finish([&] { ++report.missing; });
                        continue;
                    }
                    auto bytes = media.read(*job.copy, cache);
                    const auto data =
                        options.encode ? transcode_media(std::move(bytes), job.id, *options.encode) : std::move(bytes);
                    write_bytes(job.target, data);
                    finish([&] {
                        ++report.written;
                        report.partial += job.copy->prefetch ? 1 : 0;
                    });
                } catch (const std::exception& e) {
                    finish([&] { report.failures.push_back({job.id, e.what()}); });
                }
            }
        });
    }
    workers.clear();

    report.cancelled = stop.stop_requested() && done < jobs.size();
    std::ranges::sort(report.failures, {}, &MediaFailure::id);
    return report;
}

}  // namespace wq::audio
