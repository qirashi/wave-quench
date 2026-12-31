// wave-quench-cli xorpad: batch encrypt or decrypt BKHD headers of .bnk files.

#include "commands.h"
#include "common.h"

#include "core/files.h"
#include "core/loader.h"
#include "core/xorpad_apply.h"

#include <wwiser/parser.h>

#include <filesystem>
#include <format>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace wq::cli {
namespace {

using wwiser::path_to_utf8;

void silent_log(wwiser::LogLevel, std::string_view) {}

std::string format_hex(std::span<const std::uint8_t> bytes) {
    std::string text;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i > 0 && i % 4 == 0) {
            text += ' ';
        }
        text += std::format("{:02X}", bytes[i]);
    }
    return text;
}

int list_bundled_xorpads(const Options& options) {
    const auto entries = bundled_xorpads(options.program_folder);
    if (entries.empty()) {
        std::cerr << "no bundled xorpads found\n";
        return 1;
    }
    for (const auto& entry : entries) {
        std::cout << std::format("{}\t{}\n", entry.name, path_to_utf8(entry.file));
    }
    return 0;
}

int recover_and_export_xorpad(const Options& options) {
    if (options.output.empty()) {
        return usage();
    }
    const auto inputs = wq::collect_inputs(options.inputs);
    auto batch = wq::load_inputs(inputs, silent_log, wwiser::ParseOptions{.search_xorpad = false});
    std::vector<wq::InputFile> failed_files;
    for (const auto& failure : batch.failures) {
        if (failure.needs_xorpad && !failure.packed) {
            failed_files.push_back(failure.input);
        }
    }
    wq::Workspace temp_workspace(silent_log);
    std::vector<wq::PackedBankInput> failed_packed;
    if (options.packed_banks && !batch.packages.empty()) {
        temp_workspace.add(std::move(batch));
        std::vector<wq::PackedBankInput> packed;
        for (std::size_t i = 0; i < temp_workspace.packages().size(); ++i) {
            for (auto& input : temp_workspace.packed_bank_inputs(i)) {
                packed.push_back(std::move(input));
            }
        }
        if (!packed.empty()) {
            const auto packed_batch =
                wq::load_packed_banks(packed, silent_log, wwiser::ParseOptions{.search_xorpad = false});
            for (const auto& failure : packed_batch.failures) {
                if (!failure.needs_xorpad || !failure.packed) {
                    continue;
                }
                const auto& slot = *failure.packed;
                const auto found = std::ranges::find_if(packed, [&](const wq::PackedBankInput& bank) {
                    return bank.slot.package == slot.package && bank.slot.id == slot.id &&
                           bank.slot.language == slot.language;
                });
                if (found != packed.end()) {
                    failed_packed.push_back(*found);
                }
            }
        }
    }
    if (failed_files.empty() && failed_packed.empty()) {
        std::cerr << "error: no encrypted banks found\n";
        return 1;
    }
    const auto candidates = wq::recover_xorpad(failed_files, failed_packed, options.bank_version);
    if (candidates.empty()) {
        std::cerr << "could not recover xorpad from the encrypted bank headers\n";
        return 1;
    }
    if (candidates.size() > 1) {
        std::cerr << "multiple plausible bank versions; choose one with --bank-version:";
        for (const auto& candidate : candidates) {
            std::cerr << ' ' << candidate.version;
        }
        std::cerr << '\n';
        return 1;
    }
    const auto& chosen = candidates.front();
    std::error_code error;
    const auto out_file =
        std::filesystem::is_directory(options.output, error) ? options.output / "xorpad.bin" : options.output;
    wq::write_bytes(out_file, chosen.key);
    std::cout << format_hex(chosen.key) << '\n';
    std::cout << std::format("written {} (bank v{}, {} bytes)\n", path_to_utf8(out_file), chosen.version,
                             chosen.key.size());
    std::cerr << "note: recovered keys may guess language or flag bytes when metadata is incomplete\n";
    return 0;
}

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
    if (options.list) {
        return list_bundled_xorpads(options);
    }
    if (options.xorpad_recover) {
        return recover_and_export_xorpad(options);
    }
    if (options.xorpad.empty() && options.xorpad_name.empty()) {
        return usage();
    }
    const auto key_path =
        options.xorpad.empty() ? resolve_xorpad_by_name(options.program_folder, options.xorpad_name) : options.xorpad;
    const auto key = wq::read_bytes(key_path);
    const auto key_error = wq::validate_xorpad(key);
    if (key_error != wq::XorpadKeyError::None) {
        throw std::runtime_error(std::format("{}: {}", path_to_utf8(key_path), key_error_text(key_error)));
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
