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

std::filesystem::path executable_folder(const std::filesystem::path& argv0) {
#ifdef _WIN32
    std::wstring buffer(260, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            break;
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            return std::filesystem::path(buffer).parent_path();
        }
        buffer.resize(buffer.size() * 2);
    }
#elif defined(__linux__)
    std::error_code error;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", error);
    if (!error && !exe.empty()) {
        return exe.parent_path();
    }
#endif
    return argv0.parent_path();
}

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
    if (options.command == "check") {
        return check(options);
    }
    if (options.command == "merge-report-names") {
        return merge_report_names(options);
    }
    if (options.command == "apply") {
        return apply(options);
    }
    if (options.command != "info" && options.command != "events" && options.command != "search" &&
        options.command != "refs" && options.command != "extract" && options.command != "replace" &&
        options.command != "variant" && options.command != "encode" && options.command != "dump" &&
        options.command != "wav" && options.command != "project" && options.command != "check-streamed" &&
        options.command != "property" && options.command != "rtpc" && options.command != "state") {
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
    if (options.command == "search") {
        return search(workspace, options);
    }
    if (options.command == "refs") {
        return refs(workspace, options);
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
    options->program_folder = wq::cli::executable_folder(argv[0]);
    try {
        return run(*options);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << '\n';
        return 1;
    }
}
