#include "project/project_export.h"

#include "audio/decoder.h"
#include "audio/wav_file.h"
#include "core/files.h"
#include "core/workspace.h"
#include "i18n/texts.h"
#include "project/project_builder.h"
#include "project/project_files.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#endif

namespace wq::project {
namespace {

using i18n::Language;
using i18n::Text;

// One second of 16-bit mono silence: stands for a .wem that isn't loaded.
std::vector<std::uint8_t> silent_wav() {
    audio::Pcm silence;
    silence.channels = 1;
    silence.sample_rate = 48000;
    silence.samples.assign(48000, 0.0f);
    return audio::wav_file(silence, audio::WavSample::Pcm16);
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

// Publish a complete WAV without replacing a file created by another export in the meantime.
bool write_shared_wav(const std::filesystem::path& file, std::span<const std::uint8_t> wav, Language language) {
    static std::atomic_uint64_t sequence = 0;
    const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
    std::filesystem::create_directories(file.parent_path());
    std::filesystem::path staging;
    do {
        staging = file.parent_path() / std::format(".wq-{}-{}", now, sequence++);
    } while (!std::filesystem::create_directory(staging));

    const auto staged = staging / file.filename();
    const auto cleanup = [&] {
        std::error_code ignored;
        std::filesystem::remove(staged, ignored);
        std::filesystem::remove(staging, ignored);
    };
    try {
        write_project_file(staged, wav, language);
        std::error_code error;
#ifdef _WIN32
        if (!::MoveFileExW(staged.c_str(), file.c_str(), 0)) {
            error = std::error_code(static_cast<int>(::GetLastError()), std::system_category());
        }
#else
        std::filesystem::create_hard_link(staged, file, error);
#endif
        if (error && !std::filesystem::is_regular_file(file)) {
            throw std::filesystem::filesystem_error("publish WAV", file, error);
        }
        cleanup();
        return !error;
    } catch (...) {
        cleanup();
        throw;
    }
}

void reuse_wav(const std::filesystem::path& file, std::span<const std::uint8_t> decoded, Language language,
               ProjectExportReport& report) {
    ++report.reused_audio_files;
    if (!decoded.empty() && !std::ranges::equal(wq::read_bytes(file), decoded)) {
        report.notes.push_back(i18n::format(language, Text::ExportOriginalsDifferent, wwiser::path_to_utf8(file)));
    }
}

void write_audio(const Workspace& workspace, const ProjectModel& model, const std::filesystem::path& originals,
                 const ProjectExportOptions& options, ProjectExportReport& report, const ExportProgress& progress) {
    const Language language = options.language;
    const bool shared = !options.originals.empty();
    std::size_t failed = 0;
    std::size_t missing = 0;
    for (std::size_t i = 0; i < model.audio.size(); ++i) {
        const AudioFileJob& job = model.audio[i];
        if (progress) {
            progress(i18n::text(language, Text::ExportStageAudio), i, model.audio.size());
        }
        const auto file = originals / job.relative;
        const bool exists = shared && std::filesystem::is_regular_file(file);
        if (!options.write_audio) {
            if (exists) {
                ++report.reused_audio_files;
            } else {
                ++missing;
            }
            continue;
        }
        std::vector<std::uint8_t> wav;
        bool decode_failed = false;
        if (job.recovered) {
            // Wwise 2019's conversion of an all-zero float IR can generate NaN coefficients.
            const bool silent = std::ranges::all_of(job.recovered->samples, [](float sample) { return sample == 0; });
            wav = audio::wav_file(*job.recovered, silent ? audio::WavSample::Pcm16 : audio::WavSample::Float32);
        } else if (job.copy) {
            try {
                audio::Decoder decoder(workspace.media_bytes(*job.copy), std::format("{}.wem", job.media_id));
                wav = audio::decode_to_wav(decoder);
            } catch (const std::runtime_error&) {
                decode_failed = true;
            }
        }
        if (exists) {
            reuse_wav(file, wav, language, report);
            continue;
        }
        const bool silent = wav.empty();
        if (silent) {
            wav = silent_wav();
        }
        if (shared) {
            if (!write_shared_wav(file, wav, language)) {
                reuse_wav(file, silent ? std::span<const std::uint8_t>() : std::span<const std::uint8_t>(wav), language,
                          report);
                continue;
            }
        } else {
            write_project_file(file, wav, language);
        }
        ++report.audio_files;
        failed += decode_failed ? 1 : 0;
        report.silent_files += silent ? 1 : 0;
        report.partial_files += !silent && job.copy && job.copy->prefetch ? 1 : 0;
    }
    if (failed > 0) {
        report.notes.push_back(i18n::format(language, Text::ExportDecodeFailed, failed));
    }
    if (report.silent_files > failed) {
        report.notes.push_back(i18n::format(language, Text::ExportWemMissing, report.silent_files - failed));
    }
    if (report.partial_files > 0) {
        report.notes.push_back(i18n::format(language, Text::ExportPrefetchOnly, report.partial_files));
    }
    if (missing > 0) {
        report.notes.push_back(i18n::format(language, Text::ExportOriginalsMissing, missing));
    }
}

constexpr std::array kVersions{ProjectVersion::Wwise2019_2, ProjectVersion::Wwise2023_1};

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
        case ProjectVersion::Wwise2023_1: return "2023.1";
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
    ProjectModel model = ProjectBuilder(workspace, options, report).build();
    model.name = options.name.empty() ? wwiser::path_to_utf8(options.folder.filename()) : options.name;
    if (model.name.empty()) {
        model.name = "Project";
    }
    if (shared) {
        auto relative = originals.lexically_relative(std::filesystem::canonical(options.folder));
        model.originals = relative.empty() ? originals : relative.make_preferred();
        write_audio(workspace, model, originals, options, report, progress);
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
        write_audio(workspace, model, originals, options, report, progress);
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
    const auto model = ProjectBuilder(workspace, options, report).build();
    report.notes.clear();  // only report issues with the extracted audio
    write_audio(workspace, model, options.originals, options, report, progress);
    if (progress) {
        progress(i18n::text(language, Text::ExportStageDone), 1, 1);
    }
    return report;
}

}  // namespace wq::project
