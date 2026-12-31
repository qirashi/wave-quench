// wave-quench-cli extract: every .wem of the files, as it is or decoded.

#include "commands.h"
#include "common.h"

#include "audio/media_export.h"

#include <wwiser/errors.h>
#include <wwiser/parser.h>

#include <filesystem>
#include <format>
#include <iostream>
#include <optional>
#include <unordered_set>
#include <vector>

namespace wq::cli {

using wwiser::path_to_utf8;

namespace {

// extract: none for "wem", the .wem as it is.
std::optional<wq::audio::EncodeSettings> encode_settings(const Options& options) {
    if (options.format.empty() || options.format == "wem") {
        return std::nullopt;
    }
    return sound_settings(options);
}

// The export's failures and counts; `other_files` were written besides it.
int print_export_report(const wq::audio::MediaExportReport& report, std::size_t other_files,
                        const std::filesystem::path& output) {
    for (const auto& failure : report.failures) {
        std::cerr << std::format("error: {}.wem: {}\n", failure.id, failure.error);
    }
    std::cout << std::format("{} files written to {}", report.written + other_files, path_to_utf8(output));
    if (report.partial > 0) {
        std::cout << std::format(", {} only the start the bank keeps (open the .pck or .wem too)", report.partial);
    }
    if (report.missing > 0) {
        std::cout << std::format(", {} streamed from files that aren't open", report.missing);
    }
    std::cout << '\n';
    return report.failures.empty() ? 0 : 1;
}

// Every .wem of the open files, decoded into a usual format or as it is,
// named by id or by what plays it.
int export_sounds(const wq::Workspace& workspace, const Options& options) {
    wq::audio::MediaExportOptions export_options;
    export_options.folder = options.output;
    export_options.encode = encode_settings(options);
    export_options.naming = options.names ? wq::audio::MediaNaming::Readable : wq::audio::MediaNaming::Id;
    export_options.source_subfolders = options.source_paths;
    const auto jobs = wq::audio::all_media_jobs(workspace);
    const auto report = wq::audio::export_media(workspace, jobs, export_options, console_progress());
    return print_export_report(report, 0, options.output);
}

int export_selected(const wq::Workspace& workspace, const Options& options) {
    std::vector<std::int64_t> ids;
    std::unordered_set<std::int64_t> seen;
    const auto add_id = [&](std::int64_t id) {
        if (seen.insert(id).second) {
            ids.push_back(id);
        }
    };
    for (const auto id : options.extract_ids) {
        add_id(id);
    }
    for (const auto object_id : options.extract_objects) {
        const auto* object = workspace.hierarchy().object(object_id);
        if (!object) {
            throw wwiser::Error(std::format("object {} isn't loaded", object_id));
        }
        const auto media = workspace.hierarchy().media(*object);
        if (media.empty()) {
            std::cerr << std::format("warning: object {} plays no media\n", object_id);
            continue;
        }
        for (const auto& source : media) {
            add_id(source.source_id);
        }
    }
    if (ids.empty()) {
        std::cerr << "no matching media\n";
        return 1;
    }
    for (const auto id : ids) {
        if (!workspace.preferred_copy(id)) {
            std::cerr << std::format("error: {}.wem isn't in the loaded files\n", id);
        }
    }
    wq::audio::MediaExportOptions export_options;
    export_options.folder = options.output;
    export_options.encode = encode_settings(options);
    export_options.naming = options.names ? wq::audio::MediaNaming::Readable : wq::audio::MediaNaming::Id;
    export_options.source_subfolders = options.source_paths;
    const auto report =
        wq::audio::export_media(workspace, wq::audio::id_media_jobs(ids), export_options, console_progress());
    const int status = print_export_report(report, 0, options.output);
    return (status == 0 && report.missing == 0) ? 0 : 1;
}

// The .wem each bank keeps, in a folder named after the bank. Of a streamed
// .wem the bank keeps only the start: the whole file is taken from an open
// .pck or .wem instead.
std::vector<wq::audio::MediaJob> kept_media_jobs(const wq::Workspace& workspace) {
    std::vector<wq::audio::MediaJob> jobs;
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        const std::filesystem::path folder = workspace.banks()[i].input.file.stem();
        for (const auto& location : workspace.file_media({wq::FileKind::Bank, i})) {
            jobs.push_back({folder, location.id, location.prefetch ? std::nullopt : std::optional(location)});
        }
    }
    return jobs;
}

}  // namespace

int extract(const wq::Workspace& workspace, const Options& options) {
    if (options.output.empty()) {
        return usage();
    }
    if (!options.extract_ids.empty() || !options.extract_objects.empty()) {
        return export_selected(workspace, options);
    }
    if (!options.format.empty() || options.names || options.source_paths) {
        return export_sounds(workspace, options);
    }
    wq::audio::MediaExportOptions export_options;
    export_options.folder = options.output;
    const auto report =
        wq::audio::export_media(workspace, kept_media_jobs(workspace), export_options, console_progress());
    // "ambient.pck/": a bank of the same name has the folder "ambient/".
    std::size_t package_files = 0;
    for (const auto& package : workspace.packages()) {
        package_files += package.package->extract(options.output / package.input.file.filename());
    }
    return print_export_report(report, package_files, options.output);
}

}  // namespace wq::cli
