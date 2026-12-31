// wave-quench-cli apply: a mod project opened, its changes applied to the
// files of the game and the mod written.

#include "commands.h"
#include "common.h"
#include "i18n/texts.h"

#include "core/mod_project.h"
#include "core/zip_archive.h"

#include "audio/replacement.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <format>
#include <iostream>
#include <string_view>

namespace wq::cli {

using wwiser::path_to_utf8;

namespace {

std::string_view reason_text(wq::ApplyReason reason) {
    switch (reason) {
        case wq::ApplyReason::None: return "";
        case wq::ApplyReason::FileMissing: return "its file isn't open";
        case wq::ApplyReason::ObjectMissing: return "no such object or .wem";
        case wq::ApplyReason::FieldMissing: return "no such value in the bank";
        case wq::ApplyReason::LayoutChanged: return "the value would make the object read as other fields";
        case wq::ApplyReason::OriginalChanged: return "the game's original is another one now";
        case wq::ApplyReason::Reencoded: return "the game's .wem changed, made again from its sound";
        case wq::ApplyReason::IdChanged: return "added under another id";
        case wq::ApplyReason::MediaStillUsed:
            return i18n::text(i18n::Language::English, i18n::Text::ChangesMediaStillUsed);
        case wq::ApplyReason::Failed: return "failed";
    }
    return {};
}

void print_results(const wq::ModProject& project, const std::vector<wq::ApplyResult>& results) {
    std::size_t applied = 0;
    for (const auto& result : results) {
        if (result.status == wq::ApplyStatus::Applied) {
            ++applied;
            continue;
        }
        const auto& record = project.changes.at(result.record);
        std::cerr << std::format("{}: change {} ({}): {}{}{}\n",
                                 result.status == wq::ApplyStatus::Skipped ? "skipped" : "warning", result.record + 1,
                                 record.file.path, reason_text(result.reason), result.detail.empty() ? "" : ": ",
                                 result.detail);
    }
    std::cout << std::format("{} of {} changes applied as they were\n", applied, results.size());
}

}  // namespace

int apply(const Options& options) {
    if (options.inputs.size() != 1) {
        return usage();
    }
    const auto& file = options.inputs.front();
    const wq::ZipReader archive(file);
    const auto project = wq::read_mod_project(archive, file);

    wq::Workspace workspace(print_log);
    if (!options.xorpad.empty()) {
        workspace.set_xorpad(read_xorpad(options.xorpad));
    } else if (!options.xorpad_name.empty()) {
        workspace.set_xorpad(read_xorpad(resolve_xorpad_by_name(options.program_folder, options.xorpad_name)));
    } else if (!project.xorpad.empty()) {
        workspace.set_xorpad(project.xorpad, project.xorpad_recovered);
    } else {
        workspace.set_xorpad(wq::find_xorpad(project.game_folder));
    }
    const auto add = [&](wq::LoadBatch batch) {
        if (std::ranges::any_of(batch.failures, &wq::LoadFailure::needs_xorpad)) {
            return false;
        }
        workspace.add(std::move(batch));
        return true;
    };
    if (!add(load_with_xorpad(workspace, options, wq::project_inputs(project)))) {
        return 1;
    }
    if (const auto packed = wq::missing_packed_banks(workspace, project); !packed.empty()) {
        if (!add(load_with_xorpad(workspace, options, {}, packed))) {
            return 1;
        }
    }
    if (workspace.empty()) {
        std::cerr << "nothing loaded from " << path_to_utf8(project.game_folder) << '\n';
        return 1;
    }
    const std::string language = options.language.value_or(project.voice_language);
    if (!language.empty()) {
        choose_language(workspace, language);
    }
    const auto results = wq::apply_mod_project(workspace, project, archive, wq::audio::encode_replacement);
    print_results(project, results);
    const auto skipped = static_cast<std::size_t>(
        std::ranges::count_if(results, [](const wq::ApplyResult& r) { return r.status == wq::ApplyStatus::Skipped; }));
    if (skipped > 0 && (!options.allow_partial || skipped == results.size())) {
        if (skipped < results.size()) {
            std::cerr << std::format("error: {} of {} changes were skipped (use --allow-partial to write anyway)\n",
                                     skipped, results.size());
        } else {
            std::cerr << std::format("error: all {} changes were skipped\n", results.size());
        }
        return 1;
    }

    Options save = options;
    wq::SaveOptions save_opts = wq::export_options(project);
    save_opts.target = wq::SaveTarget::ModFolder;  // never overwrite originals automatically from a project archive
    if (save.bank_header) {
        save_opts.bank_header = save.bank_header;
    }
    if (!save.output.empty()) {
        save_opts.folder = save.output;
    }
    if (save_opts.folder.empty()) {
        std::cerr << "the project has no mod folder: give one with -o\n";
        return 1;
    }
    save.save_project.clear();
    return save_changes(workspace, save, save_opts);
}

}  // namespace wq::cli
