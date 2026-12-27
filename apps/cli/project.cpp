// wave-quench-cli project: a Wwise project made from the banks.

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
    if (options.source_paths && !options.originals.empty()) {
        return usage();
    }
    if (options.extract_originals
            ? options.originals.empty() || !options.output.empty() || options.no_audio || !options.wwise.empty()
            : options.output.empty()) {
        return usage();
    }
    wq::project::ProjectExportOptions export_options;
    export_options.folder = options.output;
    export_options.originals = options.originals;
    export_options.write_audio = !options.no_audio;
    export_options.use_object_paths = options.object_paths;
    export_options.use_source_paths = options.source_paths;
    if (options.bank_header) {
        switch (*options.bank_header) {
            case wq::HeaderMode::Plain: export_options.encrypt_banks = false; break;
            case wq::HeaderMode::Keep: export_options.encrypt_banks = workspace.has_encrypted_bank(); break;
            case wq::HeaderMode::Encrypt:
                if (!workspace.has_xorpad() && !workspace.has_encrypted_bank()) {
                    std::cerr << "error: bank headers can't be encrypted without a xorpad key\n";
                    return 1;
                }
                export_options.encrypt_banks = true;
                break;
        }
    } else {
        export_options.encrypt_banks = true;
    }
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
    std::size_t next_report = 0;
    const auto progress = [&next_report](std::string_view stage, std::size_t done, std::size_t total) {
        if (total > 1 && (done >= next_report || done == total)) {
            next_report = done + 500;
            std::cout << std::format("{} {}/{}\n", stage, done, total);
        }
    };
    const auto report = options.extract_originals ? wq::project::extract_originals(workspace, options.originals,
                                                                                   export_options.language, progress)
                                                  : wq::project::export_project(workspace, export_options, progress);
    if (!options.extract_originals) {
        std::cout << std::format(
            "written {}\n  work units {}, sounds {}, containers {}, events {} ({} actions), dialogue events {}, busses "
            "{}, "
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
    }
    if (!options.originals.empty()) {
        std::cout << std::format("  Originals: WAV written {}, reused {} (silent {}, only the start {})\n",
                                 report.audio_files, report.reused_audio_files, report.silent_files,
                                 report.partial_files);
    }
    for (const std::string& note : report.notes) {
        std::cout << "  - " << note << '\n';
    }
    return 0;
}

}  // namespace wq::cli
