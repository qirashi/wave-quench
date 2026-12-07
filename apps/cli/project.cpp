// WaveQuenchCLI project: a Wwise project made from the banks.

#include "commands.h"

#include "project/project_export.h"

#include <wwiser/parser.h>

#include <format>
#include <iostream>
#include <string>
#include <string_view>

namespace wq::cli {

using wwiser::path_to_utf8;

// A project with the objects of the banks and optional WAV files.
int project(const wq::Workspace& workspace, const Options& options) {
    if (options.output.empty()) {
        return usage();
    }
    wq::project::ProjectExportOptions export_options;
    export_options.folder = options.output;
    export_options.write_audio = !options.no_audio;
    if (!options.wwise.empty()) {
        const auto version = wq::project::project_version(options.wwise);
        if (!version) {
            std::string known;
            for (const auto supported : wq::project::project_versions()) {
                known += std::format("{}{}", known.empty() ? "" : ", ", wq::project::version_name(supported));
            }
            std::cerr << std::format("error: a Wwise {} project can't be written; versions: {}\n", options.wwise,
                                     known);
            return 1;
        }
        export_options.version = *version;
    }
    const auto report = wq::project::export_project(workspace, export_options,
                                                    [](std::string_view stage, std::size_t done, std::size_t total) {
                                                        if (total > 1 && done % 500 == 0) {
                                                            std::cout << std::format("{} {}/{}\n", stage, done, total);
                                                        }
                                                    });
    std::cout << std::format(
        "written {}\n  work units {}, sounds {}, containers {}, events {} ({} actions), dialogue events {}, busses {}, "
        "attenuations {}\n"
        "  game parameters {}, RTPC curves {}, blend tracks {}, by state {}, effects {}, ducks {}, modulators {}, "
        "3D paths {}, music {}\n"
        "  state groups {}, switch groups {}, triggers {}, soundbanks {}\n"
        "  audio files {} (silent {}, only the start {}), unknown names id_xxxxxxx_<id> (same id) {}\n",
        path_to_utf8(report.project_file), report.work_units, report.sounds, report.containers, report.events,
        report.actions, report.dialogue_events, report.busses, report.attenuations, report.game_parameters,
        report.rtpcs, report.blend_tracks, report.state_objects, report.effects, report.ducks, report.modulators,
        report.paths, report.music, report.state_groups, report.switch_groups, report.triggers, report.soundbanks,
        report.audio_files, report.silent_files, report.partial_files, report.unnamed_hashed);
    for (const std::string& note : report.notes) {
        std::cout << "  - " << note << '\n';
    }
    return 0;
}

}  // namespace wq::cli
