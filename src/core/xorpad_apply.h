#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

// Batch encryption/decryption of Wwise .bnk BKHD headers using a xorpad.bin key.
// Qt-free so the logic can be reused and unit-tested outside the GUI.

namespace wq {

enum class XorpadAction : std::uint8_t { Encrypt, Decrypt };

enum class XorpadKeyError : std::uint8_t {
    None,
    Empty,
    TooShort,
    NonZeroPrefix,
    ZeroVersionMask,
};

enum class XorpadOutcome : std::uint8_t { Processed, Skipped, Failed };

enum class XorpadFailureKind : std::uint8_t {
    None,
    TooShort,
    NotABank,
    DifferentKey,
    IoError,
};

struct XorpadJob {
    std::filesystem::path source;
    std::filesystem::path destination;
};

struct XorpadFileResult {
    std::filesystem::path source;
    std::filesystem::path destination;
    XorpadOutcome outcome = XorpadOutcome::Failed;
    XorpadFailureKind failure = XorpadFailureKind::None;
    std::string detail;
};

struct XorpadReport {
    std::size_t processed = 0;
    std::size_t skipped = 0;
    std::vector<XorpadFileResult> failures;
    bool cancelled = false;
};

struct XorpadApplyOptions {
    XorpadAction action = XorpadAction::Encrypt;
    bool create_backup = false;  // in-place only: write <file>.bak once if absent
};

// Called from worker threads, serialized under a mutex.
using XorpadProgress = std::function<void(std::size_t done, std::size_t total)>;

// Checks that `key` looks like a Wwise BKHD xorpad: at least 12 bytes, zero
// bytes for the plaintext BKHD signature and chunk size, and a non-zero
// version mask in bytes 8..11 (for at least one endianness).
XorpadKeyError validate_xorpad(std::span<const std::uint8_t> key) noexcept;

// Case-insensitive .bnk extension check.
bool is_bank_file(const std::filesystem::path& path);

// Plans jobs for explicitly chosen bank files (deduplicated by file_key).
// An empty `output_folder` means in-place modification. When multiple files
// share a filename and have a common parent folder, relative paths under that
// parent are preserved in `output_folder`.
std::vector<XorpadJob> plan_xorpad_files(std::span<const std::filesystem::path> files,
                                         const std::filesystem::path& output_folder = {});

// Plans jobs for regular .bnk files in `folder` (and subfolders if `recursive`),
// sorted by source path. An empty `output_folder` means in-place modification.
std::vector<XorpadJob> plan_xorpad_folder(const std::filesystem::path& folder, bool recursive,
                                          const std::filesystem::path& output_folder = {});

// Plans jobs for mixed bank files and folders (deduplicated by source path).
// A single folder preserves layout relative to that folder; among multiple
// inputs containing a folder, each folder goes under `<output>/<folder-name>`.
std::vector<XorpadJob> plan_xorpad_inputs(std::span<const std::filesystem::path> inputs, bool recursive,
                                          const std::filesystem::path& output_folder = {});

// Applies `key` to every job in `jobs` according to `options`.
// Throws std::invalid_argument if validate_xorpad(key) != XorpadKeyError::None.
// Per-file failures are recorded in XorpadReport::failures.
XorpadReport apply_xorpad(std::span<const XorpadJob> jobs, std::span<const std::uint8_t> key,
                          const XorpadApplyOptions& options, const XorpadProgress& progress = {},
                          std::stop_token stop = {});

}  // namespace wq
