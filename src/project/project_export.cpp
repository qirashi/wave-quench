#include "project/project_export.hpp"

#include "audio/decoder.hpp"
#include "core/workspace.hpp"
#include "project/project_builder.hpp"
#include "project/project_files.hpp"

#include <array>
#include <cstring>
#include <format>
#include <fstream>
#include <stdexcept>

namespace wwtools::project {
namespace {

void write_bytes(const std::filesystem::path& file, std::span<const std::uint8_t> bytes) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out) {
        throw std::runtime_error(std::format("Не удалось записать {}", file.string()));
    }
}

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(value >> (8 * i)));
    }
}

void put_u16(std::vector<std::uint8_t>& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

// One second of 16-bit mono silence: stands for a .wem that isn't loaded.
std::vector<std::uint8_t> silent_wav() {
    constexpr std::uint32_t rate = 48000;
    constexpr std::uint32_t data_size = rate * 2;
    std::vector<std::uint8_t> out;
    out.insert(out.end(), {'R', 'I', 'F', 'F'});
    put_u32(out, 36 + data_size);
    out.insert(out.end(), {'W', 'A', 'V', 'E', 'f', 'm', 't', ' '});
    put_u32(out, 16);
    put_u16(out, 1);  // PCM
    put_u16(out, 1);  // mono
    put_u32(out, rate);
    put_u32(out, rate * 2);
    put_u16(out, 2);
    put_u16(out, 16);
    out.insert(out.end(), {'d', 'a', 't', 'a'});
    put_u32(out, data_size);
    out.resize(out.size() + data_size, 0);
    return out;
}

void ensure_empty_folder(const std::filesystem::path& folder) {
    std::error_code error;
    if (std::filesystem::exists(folder, error) && !std::filesystem::is_empty(folder, error)) {
        throw std::runtime_error(std::format("Папка {} не пуста: выберите пустую папку для проекта", folder.string()));
    }
    std::filesystem::create_directories(folder, error);
    if (error) {
        throw std::runtime_error(std::format("Не удалось создать {}: {}", folder.string(), error.message()));
    }
}

void write_audio(const Workspace& workspace, const ProjectModel& model, const std::filesystem::path& originals,
                 ProjectExportReport& report, const ExportProgress& progress) {
    std::size_t failed = 0;
    for (std::size_t i = 0; i < model.audio.size(); ++i) {
        const AudioFileJob& job = model.audio[i];
        if (progress) {
            progress("Звук", i, model.audio.size());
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
        write_bytes(originals / job.relative, wav);
        ++report.audio_files;
    }
    if (failed > 0) {
        report.notes.push_back(std::format("Не удалось декодировать .wem, вместо них тишина: {}", failed));
    }
    if (report.silent_files > failed) {
        report.notes.push_back(
            std::format(".wem нет в открытых файлах, вместо них 1 с тишины: {}", report.silent_files - failed));
    }
    if (report.partial_files > 0) {
        report.notes.push_back(std::format(
            "Открыто только начало .wem из банка (нет .pck), WAV короче оригинала: {}", report.partial_files));
    }
}

}  // namespace

ProjectExportReport export_wwise_project(const Workspace& workspace, const ProjectExportOptions& options,
                                         const ExportProgress& progress) {
    if (workspace.banks().empty()) {
        throw std::runtime_error("Нет открытых банков");
    }
    ensure_empty_folder(options.folder);

    ProjectExportReport report;
    if (progress) {
        progress("Объекты", 0, 1);
    }
    ProjectModel model = ProjectBuilder(workspace, options, report).build();
    model.name = options.name.empty() ? options.folder.filename().string() : options.name;
    if (model.name.empty()) {
        model.name = "Project";
    }

    write_project_files(model, options.folder);
    report.project_file = options.folder / (model.name + ".wproj");
    report.work_units = model.work_units.size();
    if (options.write_audio) {
        write_audio(workspace, model, options.folder / "Originals", report, progress);
    }
    if (progress) {
        progress("Готово", 1, 1);
    }
    return report;
}

}  // namespace wwtools::project
