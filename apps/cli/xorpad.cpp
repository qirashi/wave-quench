// wave-quench-cli xorpad: batch encrypt or decrypt BKHD headers of .bnk files.

#include "commands.h"
#include "common.h"

#include "core/files.h"
#include "core/xorpad_apply.h"

#include <wwiser/parser.h>

#include <format>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace wq::cli {
namespace {

using wwiser::path_to_utf8;

std::string_view key_error_text(wq::XorpadKeyError error) {
    switch (error) {
        case wq::XorpadKeyError::None: return "ok";
        case wq::XorpadKeyError::Empty: return "xorpad key is empty";
        case wq::XorpadKeyError::TooShort: return "xorpad key must be at least 12 bytes";
        case wq::XorpadKeyError::NonZeroPrefix: return "xorpad bytes 0..7 must be zero";
        case wq::XorpadKeyError::ZeroVersionMask: return "xorpad version mask is zero";
    }
    return "invalid xorpad key";
}

std::string_view failure_text(const wq::XorpadFileResult& failure) {
    switch (failure.failure) {
        case wq::XorpadFailureKind::TooShort: return "file is too short";
        case wq::XorpadFailureKind::NotABank: return "not a Wwise bank (BKHD)";
        case wq::XorpadFailureKind::DifferentKey: return "header uses a different key or version was not recognized";
        case wq::XorpadFailureKind::IoError:
        case wq::XorpadFailureKind::None: return failure.detail;
    }
    return failure.detail;
}

}  // namespace

int xorpad(const Options& options) {
    if (options.xorpad.empty()) {
        return usage();
    }
    const auto key = wq::read_bytes(options.xorpad);
    const auto key_error = wq::validate_xorpad(key);
    if (key_error != wq::XorpadKeyError::None) {
        throw std::runtime_error(std::format("{}: {}", path_to_utf8(options.xorpad), key_error_text(key_error)));
    }
    const auto jobs = wq::plan_xorpad_inputs(options.inputs, !options.top_only, options.output);
    if (jobs.empty()) {
        std::cerr << "no bank files\n";
        return 1;
    }
    const auto action = options.xorpad_action.value_or(wq::XorpadAction::Encrypt);
    const wq::XorpadApplyOptions apply_options{action, options.backup};
    const auto report = wq::apply_xorpad(jobs, key, apply_options, console_progress());
    for (const auto& failure : report.failures) {
        std::cerr << std::format("error: {}: {}\n", path_to_utf8(failure.source), failure_text(failure));
    }
    const std::string_view verb = action == wq::XorpadAction::Encrypt ? "encrypted" : "decrypted";
    const std::string target =
        options.output.empty() ? " (in place)" : std::format(", into {}", path_to_utf8(options.output));
    std::cout << std::format("{} {}, {} skipped, {} failed{}\n", report.processed, verb, report.skipped,
                             report.failures.size(), target);
    return report.failures.empty() ? 0 : 1;
}

}  // namespace wq::cli
