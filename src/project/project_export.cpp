#include "project/project_export.h"

#include "audio/decoder.h"
#include "audio/wav_file.h"
#include "core/workspace.h"
#include "i18n/texts.h"
#include "project/project_builder.h"
#include "project/project_files.h"

#include <wwiser/parser.h>

#include <array>
#include <cstring>
#include <format>
#include <stdexcept>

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

void write_audio(const Workspace& workspace, const ProjectModel& model, const std::filesystem::path& originals,
                 Language language, ProjectExportReport& report, const ExportProgress& progress) {
    std::size_t failed = 0;
    for (std::size_t i = 0; i < model.audio.size(); ++i) {
        const AudioFileJob& job = model.audio[i];
        if (progress) {
            progress(i18n::text(language, Text::ExportStageAudio), i, model.audio.size());
        }
        std::vector<std::uint8_t> wav;
        if (job.copy) {
            try {
                audio::Decoder decoder(workspace.media_bytes(*job.copy), std::format("{}.wem", job.media_id));
                wav = audio::decode_to_wav(decoder);
                report.partial_files += job.copy->prefetch ? 1 : 0;
            } catch (const std::runtime_error&) {
                ++failed;  // reported below; the source gets silence
            }
        }
        if (wav.empty()) {
            wav = silent_wav();
            ++report.silent_files;
        }
        write_project_file(originals / job.relative, wav, language);
        ++report.audio_files;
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
}

constexpr std::array kVersions{ProjectVersion::Wwise2019_2, ProjectVersion::Wwise2023_1};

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

    write_project_files(model, options.folder, options.version, options.language);
    report.project_file = options.folder / wwiser::utf8_to_path(model.name + ".wproj");
    report.work_units = model.work_units.size();
    if (options.write_audio) {
        write_audio(workspace, model, options.folder / "Originals", options.language, report, progress);
    }
    if (progress) {
        progress(i18n::text(options.language, Text::ExportStageDone), 1, 1);
    }
    return report;
}

}  // namespace wq::project
