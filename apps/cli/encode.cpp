// wave-quench-cli encode: the .wem a sound would become.

#include "commands.h"
#include "common.h"

#include "core/files.h"

#include "audio/replacement.h"

#include <wwiser/parser.h>

#include <filesystem>
#include <format>
#include <iostream>

namespace wq::cli {

using wwiser::path_to_utf8;

// The .wem a sound would become, to listen to it or compare it.
int encode(const wq::Workspace& workspace, const Options& options) {
    if (!options.id || options.wem.empty()) {
        return usage();
    }
    const auto data = wq::audio::replacement_wem(workspace, *options.id, wq::read_bytes(options.wem), options.wem);
    const auto output =
        options.output.empty() ? std::filesystem::path(std::format("{}.wem", *options.id)) : options.output;
    wq::write_bytes(output, data);
    std::cout << std::format("written {}: {}\n", path_to_utf8(output), wem_text(data));
    return 0;
}

}  // namespace wq::cli
