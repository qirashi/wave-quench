#include "project/project_export.h"

#include "audio/decoder.h"
#include "audio/wav_file.h"
#include "core/media_reader.h"
#include "core/workspace.h"
#include "i18n/texts.h"
#include "project/project_builder.h"
#include "project/project_files.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <exception>
#include <format>
#include <fstream>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <unordered_set>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace wq::project {
namespace {

using i18n::Language;
using i18n::Text;

// One second of 16-bit mono silence: stands for a .wem that isn't loaded.
const std::vector<std::uint8_t>& silent_wav_bytes() {
    static const std::vector<std::uint8_t> cached = [] {
        audio::Pcm silence;
        silence.channels = 1;
        silence.sample_rate = 48000;
        silence.samples.assign(48000, 0.0f);
        return audio::wav_file(silence, audio::WavSample::Pcm16);
    }();
    return cached;
}

void ensure_empty_folder(const std::filesystem::path& folder, Language language) {
    std::error_code error;
    if (std::filesystem::exists(folder, error) && !std::filesystem::is_empty(folder, error)) {
        throw std::runtime_error(i18n::format(language, Text::ExportFolderNotEmpty, folder.string()));
    }
    std::filesystem::create_directories(folder, error);
    if (error) {
        throw std::runtime_error(i18n::format(language, Text::ExportCouldntCreate, folder.string(), error.message()));
    }
}

std::filesystem::path existing_originals(const std::filesystem::path& folder, Language language) {
    std::error_code error;
    if (!std::filesystem::is_directory(folder, error)) {
        throw std::runtime_error(i18n::format(language, Text::ExportOriginalsNotFound, wwiser::path_to_utf8(folder)));
    }
    return std::filesystem::canonical(folder);
}

void ensure_directory(const std::filesystem::path& folder) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    std::error_code check_error;
    if (error && !std::filesystem::is_directory(folder, check_error)) {
        throw std::filesystem::filesystem_error("create WAV folder", folder, error);
    }
}

void write_direct_file(const std::filesystem::path& file, std::span<const std::uint8_t> bytes, Language language) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) {
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
        throw std::runtime_error(i18n::format(language, Text::ExportCouldntWrite, file.string()));
    }
}

// Publish a complete WAV without replacing a file created by another export in the meantime.
bool write_shared_wav(const std::filesystem::path& file, std::span<const std::uint8_t> wav, Language language) {
    static std::atomic_uint64_t sequence = 0;
#ifdef _WIN32
    const auto pid = static_cast<std::uint64_t>(::_getpid());
#else
    const auto pid = static_cast<std::uint64_t>(::getpid());
#endif
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto parent = file.parent_path();
    ensure_directory(parent);
    const auto staged = parent / wwiser::utf8_to_path(std::format(".wq-{}-{}-{}.tmp", pid, now, sequence++));
    const auto cleanup = [&] {
        std::error_code ignored;
        std::filesystem::remove(staged, ignored);
    };
    try {
        write_direct_file(staged, wav, language);
        std::error_code error;
#ifdef _WIN32
        if (!::MoveFileExW(staged.c_str(), file.c_str(), 0)) {
            error = std::error_code(static_cast<int>(::GetLastError()), std::system_category());
        }
#else
        std::filesystem::create_hard_link(staged, file, error);
#endif
        std::error_code check_error;
        if (error && !std::filesystem::is_regular_file(file, check_error)) {
            throw std::filesystem::filesystem_error("publish WAV", file, error);
        }
        cleanup();
        return !error;
    } catch (...) {
        cleanup();
        throw;
    }
}

void precreate_parent_folders(const ProjectModel& model, const std::filesystem::path& originals) {
    std::unordered_set<std::filesystem::path::string_type> created;
    for (const AudioFileJob& job : model.audio) {
        const auto parent = (originals / job.relative).parent_path();
        if (created.insert(parent.native()).second) {
            ensure_directory(parent);
        }
    }
}

std::vector<std::size_t> sorted_audio_order(const ProjectModel& model, const MediaReader& media) {
    std::vector<std::size_t> order(model.audio.size());
    std::iota(order.begin(), order.end(), 0);
    struct SortKey {
        bool has_copy = false;
        FileKind kind = FileKind::Bank;
        std::size_t file_index = 0;
        std::uint64_t offset = 0;
        std::size_t job_index = 0;
    };
    std::vector<SortKey> keys(model.audio.size());
    for (std::size_t i = 0; i < model.audio.size(); ++i) {
        const AudioFileJob& job = model.audio[i];
        keys[i].job_index = i;
        if (job.copy) {
            keys[i].has_copy = true;
            keys[i].kind = job.copy->file.kind;
            keys[i].file_index = job.copy->file.index;
            keys[i].offset = media.sort_offset(*job.copy);
        }
    }
    std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
        const auto& ka = keys[a];
        const auto& kb = keys[b];
        return std::tie(ka.has_copy, ka.kind, ka.file_index, ka.offset, ka.job_index) <
               std::tie(kb.has_copy, kb.kind, kb.file_index, kb.offset, kb.job_index);
    });
    return order;
}

void write_audio(const MediaReader& media, const ProjectModel& model, const std::filesystem::path& originals,
                 const ProjectExportOptions& options, ProjectExportReport& report, const ExportProgress& progress) {
    const std::size_t total = model.audio.size();
    if (total == 0) {
        return;
    }
    const Language language = options.language;
    const bool shared = !options.originals.empty();
    const std::string_view stage = i18n::text(language, Text::ExportStageAudio);

    if (!shared && options.write_audio) {
        precreate_parent_folders(model, originals);
    }

    const std::vector<std::size_t> order = sorted_audio_order(model, media);

    if (progress) {
        progress(stage, 0, total);
    }

    std::atomic<std::size_t> next{0};
    std::atomic<std::size_t> completed{0};
    std::atomic<std::size_t> audio_files{0};
    std::atomic<std::size_t> reused_audio_files{0};
    std::atomic<std::size_t> silent_files{0};
    std::atomic<std::size_t> partial_files{0};
    std::atomic<std::size_t> failed{0};
    std::atomic<std::size_t> missing{0};
    std::atomic<bool> has_error{false};
    std::exception_ptr error;
    std::mutex error_mutex;
    std::mutex progress_mutex;
    auto last_report = std::chrono::steady_clock::now();
    std::size_t last_reported = 0;

    const auto report_progress = [&](std::size_t done) {
        if (!progress) {
            return;
        }
        if (done == total) {
            const std::lock_guard lock(progress_mutex);
            if (last_reported < total) {
                last_reported = total;
                progress(stage, total, total);
            }
            return;
        }
        std::unique_lock lock(progress_mutex, std::try_to_lock);
        if (!lock.owns_lock()) {
            return;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - last_report < std::chrono::milliseconds(50)) {
            return;
        }
        const std::size_t current = completed.load(std::memory_order_relaxed);
        if (current > last_reported) {
            last_report = now;
            last_reported = current;
            progress(stage, last_reported, total);
        }
    };

    const std::size_t threads = std::min<std::size_t>(total, std::max(1u, std::thread::hardware_concurrency()));
    const std::size_t chunk = std::clamp<std::size_t>(total / (threads * 8), 1, 16);

    const auto work = [&] {
        MediaReader::StreamCache cache;
        while (!has_error.load(std::memory_order_relaxed)) {
            const std::size_t begin = next.fetch_add(chunk, std::memory_order_relaxed);
            if (begin >= total) {
                return;
            }
            const std::size_t end = std::min(begin + chunk, total);
            try {
                for (std::size_t pos = begin; pos < end; ++pos) {
                    if (has_error.load(std::memory_order_relaxed)) {
                        return;
                    }
                    const AudioFileJob& job = model.audio[order[pos]];
                    const auto file = originals / job.relative;
                    std::error_code ec;
                    const bool exists = shared && std::filesystem::is_regular_file(file, ec);
                    if (!options.write_audio) {
                        if (exists) {
                            reused_audio_files.fetch_add(1, std::memory_order_relaxed);
                        } else {
                            missing.fetch_add(1, std::memory_order_relaxed);
                        }
                        report_progress(completed.fetch_add(1, std::memory_order_relaxed) + 1);
                        continue;
                    }
                    if (exists) {
                        reused_audio_files.fetch_add(1, std::memory_order_relaxed);
                        report_progress(completed.fetch_add(1, std::memory_order_relaxed) + 1);
                        continue;
                    }
                    std::vector<std::uint8_t> wav;
                    bool decode_failed = false;
                    if (job.recovered) {
                        // Wwise 2019's conversion of an all-zero float IR can generate NaN coefficients.
                        const bool silent =
                            std::ranges::all_of(job.recovered->samples, [](float sample) { return sample == 0; });
                        wav = audio::wav_file(*job.recovered,
                                              silent ? audio::WavSample::Pcm16 : audio::WavSample::Float32);
                    } else if (job.copy) {
                        try {
                            audio::Decoder decoder(media.read(*job.copy, cache), std::format("{}.wem", job.media_id));
                            wav = audio::decode_to_wav(decoder);
                        } catch (const wwiser::ReaderError&) {
                            throw;
                        } catch (const std::runtime_error&) {
                            decode_failed = true;
                        }
                    }
                    const bool silent = wav.empty();
                    const std::span<const std::uint8_t> output =
                        silent ? std::span<const std::uint8_t>(silent_wav_bytes())
                               : std::span<const std::uint8_t>(wav);
                    if (shared) {
                        if (!write_shared_wav(file, output, language)) {
                            reused_audio_files.fetch_add(1, std::memory_order_relaxed);
                            report_progress(completed.fetch_add(1, std::memory_order_relaxed) + 1);
                            continue;
                        }
                    } else {
                        write_direct_file(file, output, language);
                    }
                    audio_files.fetch_add(1, std::memory_order_relaxed);
                    if (decode_failed) {
                        failed.fetch_add(1, std::memory_order_relaxed);
                    }
                    if (silent) {
                        silent_files.fetch_add(1, std::memory_order_relaxed);
                    } else if (job.copy && job.copy->prefetch) {
                        partial_files.fetch_add(1, std::memory_order_relaxed);
                    }
                    report_progress(completed.fetch_add(1, std::memory_order_relaxed) + 1);
                }
            } catch (...) {
                const std::lock_guard lock(error_mutex);
                if (!error) {
                    error = std::current_exception();
                }
                has_error.store(true, std::memory_order_relaxed);
                return;
            }
        }
    };

    {
        std::vector<std::jthread> workers;
        workers.reserve(threads > 0 ? threads - 1 : 0);
        for (std::size_t i = 1; i < threads; ++i) {
            workers.emplace_back(work);
        }
        work();
    }
    if (error) {
        std::rethrow_exception(error);
    }

    report.audio_files += audio_files.load();
    report.reused_audio_files += reused_audio_files.load();
    report.silent_files += silent_files.load();
    report.partial_files += partial_files.load();
    const std::size_t failed_count = failed.load();
    const std::size_t missing_count = missing.load();

    if (failed_count > 0) {
        report.notes.push_back(i18n::format(language, Text::ExportDecodeFailed, failed_count));
    }
    if (report.silent_files > failed_count) {
        report.notes.push_back(i18n::format(language, Text::ExportWemMissing, report.silent_files - failed_count));
    }
    if (report.partial_files > 0) {
        report.notes.push_back(i18n::format(language, Text::ExportPrefetchOnly, report.partial_files));
    }
    if (missing_count > 0) {
        report.notes.push_back(i18n::format(language, Text::ExportOriginalsMissing, missing_count));
    }
}

constexpr std::array kVersions{ProjectVersion::Wwise2019_2, ProjectVersion::Wwise2021_1, ProjectVersion::Wwise2023_1,
                               ProjectVersion::Wwise2024_1, ProjectVersion::Wwise2025_1};

std::vector<std::uint8_t> resolve_project_xorpad(const Workspace& workspace) {
    if (workspace.has_xorpad()) {
        return *workspace.bank_options().xorpad;
    }
    for (const auto& bank : workspace.banks()) {
        if (!bank.root) {
            continue;
        }
        const auto key = bank.root->reader().xorpad();
        if (!key.empty()) {
            return {key.begin(), key.end()};
        }
    }
    return {};
}

}  // namespace

std::span<const ProjectVersion> project_versions() {
    return kVersions;
}

std::string_view version_name(ProjectVersion version) {
    switch (version) {
        case ProjectVersion::Wwise2019_2: return "2019.2";
        case ProjectVersion::Wwise2021_1: return "2021.1";
        case ProjectVersion::Wwise2023_1: return "2023.1";
        case ProjectVersion::Wwise2024_1: return "2024.1";
        case ProjectVersion::Wwise2025_1: return "2025.1";
    }
    return {};
}

std::optional<ProjectVersion> project_version(std::string_view name) {
    for (const auto version : kVersions) {
        if (version_name(version) == name) {
            return version;
        }
    }
    return std::nullopt;
}

ProjectExportReport export_project(const Workspace& workspace, const ProjectExportOptions& options,
                                   const ExportProgress& progress) {
    if (workspace.banks().empty()) {
        throw std::runtime_error(std::string(i18n::text(options.language, Text::ExportNoBanks)));
    }
    const bool shared = !options.originals.empty();
    const auto originals =
        shared ? existing_originals(options.originals, options.language) : options.folder / "Originals";
    ensure_empty_folder(options.folder, options.language);

    ProjectExportReport report;
    if (progress) {
        progress(i18n::text(options.language, Text::ExportStageObjects), 0, 1);
    }
    MediaReader media(workspace);
    ProjectModel model = ProjectBuilder(workspace, media, options, report).build();
    model.name = options.name.empty() ? wwiser::path_to_utf8(options.folder.filename()) : options.name;
    if (model.name.empty()) {
        model.name = "Project";
    }
    if (shared) {
        auto relative = originals.lexically_relative(std::filesystem::canonical(options.folder));
        model.originals = relative.empty() ? originals : relative.make_preferred();
        write_audio(media, model, originals, options, report, progress);
    }

    if (options.encrypt_banks) {
        model.xorpad = resolve_project_xorpad(workspace);
        if (!model.xorpad.empty() && workspace.has_xorpad() && workspace.xorpad_recovered()) {
            report.notes.emplace_back(i18n::text(options.language, Text::ExportXorpadRecovered));
        }
    }
    write_project_files(model, options.folder, options.version, options.language);
    report.project_file = options.folder / wwiser::utf8_to_path(model.name + ".wproj");
    report.work_units = model.work_units.size();
    if (!shared && options.write_audio) {
        write_audio(media, model, originals, options, report, progress);
    }
    if (progress) {
        progress(i18n::text(options.language, Text::ExportStageDone), 1, 1);
    }
    return report;
}

ProjectExportReport extract_originals(const Workspace& workspace, const std::filesystem::path& originals,
                                      Language language, const ExportProgress& progress) {
    if (workspace.banks().empty()) {
        throw std::runtime_error(std::string(i18n::text(language, Text::ExportNoBanks)));
    }
    ProjectExportOptions options;
    options.originals = existing_originals(originals, language);
    options.language = language;
    ProjectExportReport report;
    if (progress) {
        progress(i18n::text(language, Text::ExportStageObjects), 0, 1);
    }
    MediaReader media(workspace);
    const auto model = ProjectBuilder(workspace, media, options, report).build();
    report.notes.clear();  // only report issues with the extracted audio
    write_audio(media, model, options.originals, options, report, progress);
    if (progress) {
        progress(i18n::text(language, Text::ExportStageDone), 1, 1);
    }
    return report;
}

}  // namespace wq::project
