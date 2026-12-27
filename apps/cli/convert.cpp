// wave-quench-cli convert: sound files into another format; no banks needed.

#include "commands.h"
#include "common.h"

#include "audio/batch_convert.h"

#include <wwiser/parser.h>

#include <format>
#include <iostream>

namespace wq::cli {

using wwiser::path_to_utf8;

// Sound files into another format; no banks needed.
int convert(const Options& options) {
    if (options.output.empty() || options.format.empty()) {
        return usage();
    }
    const auto settings = sound_settings(options);
    const auto jobs = wq::audio::plan_inputs(options.inputs, options.output, settings.format, !options.top_only);
    if (jobs.empty()) {
        std::cerr << "no sound files\n";
        return 1;
    }
    const auto report = wq::audio::convert_files(jobs, settings, !options.skip_existing, console_progress());
    for (const auto& failure : report.failures) {
        std::cerr << std::format("error: {}: {}\n", path_to_utf8(failure.source), failure.error);
    }
    std::cout << std::format("{} converted, {} skipped (existing), {} failed, into {}\n", report.converted,
                             report.skipped, report.failures.size(), path_to_utf8(options.output));
    return report.failures.empty() ? 0 : 1;
}

}  // namespace wq::cli
