// WaveQuenchCLI replace: a .wem replaced by a sound, or every sound of a folder in place of the .wem it names.

#include "commands.h"
#include "common.h"

#include "core/files.h"
#include "core/replace_matching.h"

#include "audio/batch_replace.h"
#include "audio/replacement.h"

#include <wwiser/parser.h>

#include <cstdint>
#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace wq::cli {

using wwiser::path_to_utf8;

namespace {

std::string miss_text(const wq::FileMiss& miss) {
    const auto ids = [&miss] {
        std::string text;
        for (const auto id : miss.candidates) {
            text += std::format("{}{}.wem", text.empty() ? "" : ", ", id);
        }
        return text;
    };
    switch (miss.reason) {
        case wq::MissReason::UnknownId: return "no bank or package has this id";
        case wq::MissReason::NotLoaded:
            return miss.name.empty() ? "its .wem isn't loaded (load its .pck or .wem)"
                                     : std::format("{}: its .wem isn't loaded", miss.name);
        case wq::MissReason::UnknownName: return "no id, event, sound or source file of this name";
        case wq::MissReason::SeveralMedia:
            return std::format("{} plays several .wem: {} (--every-wem replaces all)", miss.name, ids());
        case wq::MissReason::SeveralFiles: return std::format("another file replaces {} too", ids());
    }
    return {};
}

std::string match_text(const wq::FileMatch& match) {
    switch (match.kind) {
        case wq::MatchKind::Id: return std::format("{}.wem", match.id);
        case wq::MatchKind::Event: return std::format("{}.wem (event {})", match.id, match.name);
        case wq::MatchKind::Object: return std::format("{}.wem (sound {})", match.id, match.name);
        case wq::MatchKind::Source: return std::format("{}.wem (source {}.wav)", match.id, match.name);
    }
    return {};
}

// "sfx.bnk (start), sfx.pck": where the copies of a .wem are replaced.
std::string copies_text(const wq::Workspace& workspace, std::int64_t id) {
    std::string text;
    for (const auto& copy : workspace.locate_media(id)) {
        text += std::format("{}{}{}", text.empty() ? "" : ", ", workspace.location_name(copy),
                            copy.prefetch ? " (start)" : "");
    }
    return text;
}

// Every sound of a folder in place of the .wem it names.
int replace_folder(wq::Workspace& workspace, const Options& options) {
    const auto files = wq::audio::replacement_files(options.folder, !options.top_only);
    const auto plan = wq::match_files(workspace, files, options.every_wem);
    for (const auto& miss : plan.misses) {
        std::cerr << std::format("skipped {}: {}\n", path_to_utf8(miss.file.lexically_relative(options.folder)),
                                 miss_text(miss));
    }
    std::vector<wq::audio::ReplaceJob> jobs;
    for (const auto& match : plan.matches) {
        std::cout << std::format("{} -> {} in {}\n", path_to_utf8(match.file.lexically_relative(options.folder)),
                                 match_text(match), copies_text(workspace, match.id));
        jobs.push_back({match.file, match.id, std::nullopt});
    }
    if (jobs.empty()) {
        std::cerr << std::format("no sound of {} matches a loaded .wem\n", path_to_utf8(options.folder));
        return 1;
    }
    auto prepared = wq::audio::prepare_replacements(workspace, jobs);
    for (const auto& failure : prepared.failures) {
        std::cerr << std::format("error: {} -> {}.wem: {}\n", path_to_utf8(failure.file), failure.id, failure.error);
    }
    const auto ready = prepared.ready.size();
    workspace.replace_media(std::move(prepared.ready));
    std::cout << std::format("{} replaced, {} failed, {} skipped\n", ready, prepared.failures.size(),
                             plan.misses.size());
    const int saved = save_changes(workspace, options);
    return prepared.failures.empty() ? saved : 1;
}

}  // namespace

int replace(wq::Workspace& workspace, const Options& options) {
    if (options.output.empty() || (options.folder.empty() && (!options.id || options.wem.empty()))) {
        return usage();
    }
    if (!options.folder.empty()) {
        return replace_folder(workspace, options);
    }
    auto data = wq::audio::replacement_wem(workspace, *options.id, wq::read_bytes(options.wem), options.wem);
    std::cout << std::format("new: {}\n", wem_text(data));
    const auto copies = workspace.replace_media(*options.id, std::move(data), options.wem);
    if (copies == 0) {
        std::cerr << std::format("{}.wem isn't in the loaded files\n", *options.id);
        return 1;
    }
    return save_changes(workspace, options);
}

}  // namespace wq::cli
