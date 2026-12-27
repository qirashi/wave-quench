#include "commands.h"
#include "common.h"
#include "options.h"

#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>

#ifdef _WIN32
#include <windows.h>
#endif

namespace wq::cli {

namespace {

int run(Options& options) {
    if (options.command == "fnv") {
        return fnv(options);
    }
    if (options.command == "convert") {
        return convert(options);
    }
    if (options.command == "xorpad") {
        return xorpad(options);
    }
    if (options.command == "find") {
        return find(options);
    }
    if (options.command == "merge-report-names") {
        return merge_report_names(options);
    }
    if (options.command == "apply") {
        return apply(options);
    }
    if (options.command != "info" && options.command != "events" && options.command != "extract" &&
        options.command != "replace" && options.command != "variant" && options.command != "encode" &&
        options.command != "dump" && options.command != "wav" && options.command != "project" &&
        options.command != "check-streamed" && options.command != "property" &&
        options.command != "rtpc" && options.command != "state") {
        return usage();
    }
    auto workspace = open_workspace(options);
    if (workspace.empty()) {
        std::cerr << "nothing loaded\n";
        return 1;
    }
    if (options.command == "property" || options.command == "rtpc" || options.command == "state") {
        return properties(workspace, options);
    }
    if (options.command == "info") {
        return info(workspace);
    }
    if (options.command == "check-streamed") {
        return check_streamed(workspace);
    }
    if (options.command == "events") {
        return events(workspace);
    }
    if (options.command == "extract") {
        return extract(workspace, options);
    }
    if (options.command == "replace") {
        return replace(workspace, options);
    }
    if (options.command == "variant") {
        return variant(workspace, options);
    }
    if (options.command == "encode") {
        return encode(workspace, options);
    }
    if (options.command == "wav") {
        return wav(workspace, options);
    }
    if (options.command == "project") {
        return project(workspace, options);
    }
    return dump(workspace, options);
}

}  // namespace

}  // namespace wq::cli

using wq::cli::parse_arguments;
using wq::cli::run;
using wq::cli::usage;

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
#else
int main(int argc, char** argv) {
#endif
    auto options = parse_arguments({argv + 1, argv + argc});
    if (!options) {
        return usage();
    }
    options->program_folder = std::filesystem::path(argv[0]).parent_path();
    try {
        return run(*options);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}
