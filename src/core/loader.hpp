#pragma once

#include <wwiser/log.hpp>
#include <wwiser/name_db.hpp>
#include <wwiser/names.hpp>
#include <wwiser/node.hpp>
#include <wwiser/package.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// Reading the files the user opens: banks, packages and loose .wem. Doesn't
// touch what is already loaded, so it can run on a worker thread.

namespace wwtools {

enum class FileKind : std::uint8_t { Bank, Package, Media };

// A file to load and the folder it was opened from: saving into a mod folder
// keeps the path below that folder.
struct InputFile {
    std::filesystem::path file;
    std::filesystem::path base;
    FileKind kind = FileKind::Bank;
    bool in_folder = false;  // found in the opened folder `base`, not opened by itself
};

// Kind of a file by its extension, or nothing for files we don't read.
std::optional<FileKind> file_kind(const std::filesystem::path& file);

// Files and folders (searched recursively) as files to load, in a stable order.
std::vector<InputFile> collect_inputs(std::span<const std::filesystem::path> paths);

struct LoadedBank {
    InputFile input;
    std::unique_ptr<wwiser::Root> root;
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

struct LoadBatch {
    std::vector<LoadedBank> banks;
    std::vector<LoadedPackage> packages;
    std::vector<LoadedMedia> media;
    std::size_t failed = 0;
};

// Files that can't be read are reported through the logger and counted.
LoadBatch load_inputs(std::span<const InputFile> inputs, const wwiser::Logger& logger);

// What the names are looked up in.
struct NameSources {
    std::vector<std::filesystem::path> lists;  // wwnames.txt besides the ones next to the banks
    std::vector<std::filesystem::path> bases;  // .wwnames, after everything else: names found so are kept
    std::shared_ptr<const wwiser::NameDb> database;
};

// Loads wwnames.db3 if the file exists; errors are logged.
std::shared_ptr<const wwiser::NameDb> load_name_db(const std::filesystem::path& file, const wwiser::Logger& logger);

// Names of all `banks` from their companion files, the lists and the database.
// The names of SoundbanksInfo next to the banks and one folder up are added
// once more without ids: WoTB's lists events, states and parameters by name
// only, and wwiser takes a name from it only together with an "Id". The ids
// of those objects are hashes of the names, so a name is kept if it hashes.
// The name bases come last and only name IDs left without a name.
std::shared_ptr<wwiser::Names> load_names(std::span<const wwiser::Root* const> banks, const NameSources& sources,
                                          const wwiser::Logger& logger);

}  // namespace wwtools
