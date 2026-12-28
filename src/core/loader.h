#pragma once

#include "core/event_reports.h"

#include <wwiser/log.h>
#include <wwiser/names.h>
#include <wwiser/node.h>
#include <wwiser/package.h>
#include <wwiser/parser.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Reading the files the user opens: banks, packages and loose .wem. Doesn't
// touch what is already loaded, so it can run on a worker thread.

namespace wq {

enum class FileKind : std::uint8_t { Bank, Package, Media };

// A file to load and the folder it was opened from: saving into a mod folder
// keeps the path below that folder.
struct InputFile {
    std::filesystem::path file;
    std::filesystem::path base;
    FileKind kind = FileKind::Bank;
    bool in_folder = false;  // found in the opened folder `base`, not opened by itself
    std::optional<std::uint64_t> size{};  // known from directory listing (loose .wem)
};

// Kind of a file by its extension, or nothing for files we don't read.
std::optional<FileKind> file_kind(const std::filesystem::path& file);

// SoundbanksInfo.json of a folder, else its .xml.
std::optional<std::filesystem::path> soundbanks_info(const std::filesystem::path& folder);

// The same file under any spelling of its path (case, "..", separators),
// without touching the disk.
std::string file_key(const std::filesystem::path& file);

// Reads a key from the opened sound folder or its immediate parent.
std::optional<std::vector<std::uint8_t>> find_xorpad(const std::filesystem::path& folder,
                                                    std::filesystem::path* source = nullptr, bool search_parent = true);

// Files and folders (searched recursively) as files to load, in a stable order.
std::vector<InputFile> collect_inputs(std::span<const std::filesystem::path> paths);

// The entry of a package that holds a bank.
struct PackedSlot {
    std::size_t package = 0;  // index in the workspace
    std::uint32_t language = 0;
    std::uint64_t id = 0;
};

struct LoadedBank {
    InputFile input;
    std::unique_ptr<wwiser::Root> root;
    std::optional<PackedSlot> packed{};  // read from a package, without a file of its own
};

struct LoadedPackage {
    InputFile input;
    std::unique_ptr<wwiser::Package> package;
};

// A streamed .wem next to the banks, named after its id ("123456.wem").
struct LoadedMedia {
    InputFile input;
    std::int64_t id = 0;
    std::uint64_t size = 0;
};

struct LoadFailure {
    InputFile input;
    std::optional<PackedSlot> packed;
    std::string reason;
    bool needs_xorpad = false;
};

struct LoadBatch {
    std::vector<LoadedBank> banks;
    std::vector<LoadedPackage> packages;
    std::vector<LoadedMedia> media;
    std::vector<LoadFailure> failures;
};

// Files that can't be read are returned with the reason and reported to the logger.
// The files are read on all cores, the result keeps the order of `inputs`.
LoadBatch load_inputs(std::span<const InputFile> inputs, const wwiser::Logger& logger,
                      const wwiser::ParseOptions& options);

// A bank kept only in a package, without a .bnk next to it. Its `input` is
// a .bnk named after the bank, next to the package (in the folder of its
// language, as the game keeps language banks); no such file is on disk.
struct PackedBankInput {
    InputFile input;
    PackedSlot slot;
    std::reference_wrapper<const wwiser::Package> package;  // kept open by the workspace during the load
    wwiser::PackageEntry entry;
};

// Banks that can't be read are returned with the reason and reported to the logger.
LoadBatch load_packed_banks(std::span<const PackedBankInput> inputs, const wwiser::Logger& logger,
                            const wwiser::ParseOptions& options);

// Prefer Init.bnk and banks with ID and language metadata, then corroborated folder guesses.
std::vector<wwiser::XorpadCandidate> recover_xorpad(std::span<const InputFile> files,
                                                    std::span<const PackedBankInput> packed,
                                                    std::optional<std::uint32_t> version = std::nullopt);

// What the names are looked up in.
struct NameSources {
    std::vector<std::filesystem::path> lists;  // wwnames.txt besides the ones next to the banks
    std::vector<std::filesystem::path> bases;  // .wqn, after everything else: names found so are kept
    // Folders of the packages: their SoundbanksInfo names the banks kept
    // only in them, and the objects of those banks.
    std::vector<std::filesystem::path> package_folders;
    bool reports = false;  // also read what the reports say of the events (event_reports.h)
};

// Names of the open banks; the files read for them are remembered, so that
// the names of more banks can be added later. What the reports say of the
// events comes with them (event_reports.h).
struct NameSet {
    std::shared_ptr<wwiser::Names> names;
    std::shared_ptr<EventReports> reports;

    // A copy with names of its own, to add to while this one is in use.
    NameSet copy() const;
};

// Names of all `banks` from their companion files, the lists and the name bases.
// When both formats exist, JSON supplies names and XML fills in missing
// object paths. JSON strings are unescaped. The names of SoundbanksInfo next
// to the packages and one folder up (the banks of a language lie in a
// subfolder) are read too. The name bases come last and only name IDs left
// without a name.
NameSet load_names(std::span<const wwiser::Root* const> banks, const NameSources& sources,
                   const wwiser::Logger& logger);

// Adds the names of the `added` banks to `set`, reading only the files not
// read for it before. The name bases were added to `set` already. Names in
// use are changed by lookups (wwiser::Names::find): add to a copy.
void add_names(NameSet& set, std::span<const wwiser::Root* const> added, const NameSources& sources,
               const wwiser::Logger& logger);

}  // namespace wq
