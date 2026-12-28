#include "core/mod_project.h"

#include "core/files.h"
#include "core/mod_project_json.h"
#include "core/strings.h"
#include "core/zip_archive.h"

#include <wwiser/parser.h>

#include <algorithm>
#include <cctype>
#include <format>
#include <map>
#include <stdexcept>
#include <system_error>
#include <unordered_set>

namespace wq {
namespace {

constexpr std::string_view kProjectEntry = "project.json";
constexpr int kMaxFoldersUp = 2;

std::string generic_text(const std::filesystem::path& path) {
    std::string text = wwiser::path_to_utf8(path);
    std::ranges::replace(text, '\\', '/');
    return text;
}

bool is_windows_drive_path(std::string_view text) noexcept {
    return text.size() >= 3 && std::isalpha(static_cast<unsigned char>(text[0])) && text[1] == ':' &&
           (text[2] == '/' || text[2] == '\\');
}

bool is_portable_absolute(std::string_view text) noexcept {
    return is_windows_drive_path(text) || text.starts_with('/') || text.starts_with('\\');
}

std::filesystem::path portable_path(std::string_view text) {
    std::string normalized(text);
    std::ranges::replace(normalized, '\\', '/');
    return wwiser::utf8_to_path(normalized);
}

std::filesystem::path abs_normal(const std::filesystem::path& path) {
    std::error_code error;
    const auto absolute = std::filesystem::absolute(path, error);
    return (error ? path : absolute).lexically_normal();
}

// `path` below `base` ("." for `base` itself), or nothing if it is more than
// `up` folders above it or on another drive.
std::optional<std::filesystem::path> near_path(const std::filesystem::path& path, const std::filesystem::path& base,
                                               int up) {
    const auto normal = abs_normal(path);
    const auto from = abs_normal(base);
    if (normal.root_name() != from.root_name()) {
        return std::nullopt;
    }
    const auto relative = normal.lexically_relative(from);
    if (relative.empty()) {
        return std::nullopt;
    }
    int ups = 0;
    for (const auto& part : relative) {
        if (part != "..") {
            break;
        }
        ++ups;
    }
    return ups <= up ? std::optional(relative) : std::nullopt;
}

// A file of the game below its folder, else its whole path.
std::string game_path_text(const std::filesystem::path& file, const std::filesystem::path& game_folder) {
    const auto relative = near_path(file, game_folder, 0);
    return generic_text(relative ? *relative : file.lexically_normal());
}

ProjectFile project_file_of(const Workspace& workspace, FileRef file, const std::filesystem::path& game_folder) {
    if (file.kind == FileKind::Bank) {
        const auto& bank = workspace.banks().at(file.index);
        if (const auto home = workspace.home_packed_bank(file.index); bank.in_package && home) {
            const auto language = workspace.copy_language({{FileKind::Package, home->first}, 0, home->second});
            return ProjectFile{game_path_text(workspace.packages().at(home->first).input.file, game_folder),
                               bank.root->id().value_or(0), language};
        }
    }
    return {game_path_text(workspace.input(file).file, game_folder)};
}

// The new .wem and the sounds they were made from, each once.
class ArchiveContent {
public:
    ArchiveContent(ZipWriter& zip, const ZipReader* previous, const ModProject* previous_project,
                   std::vector<std::filesystem::path>& missing)
        : zip_(zip), previous_(previous), previous_project_(previous_project), missing_(missing) {}

    std::string wem(std::int64_t id, std::span<const std::uint8_t> bytes) {
        std::string entry = std::format("wem/{}-{}.wem", id, content_hash(bytes));
        if (written_.insert(entry).second) {
            zip_.add(entry, bytes, false);
        }
        return entry;
    }

    // Copy an entry from the previous archive directly without re-encoding.
    void carry(const std::string& entry, bool is_compressible) {
        if (!entry.empty() && previous_ && previous_->contains(entry) && written_.insert(entry).second) {
            zip_.add(entry, previous_->read(entry), is_compressible);
        }
    }

    // Only PCM shrinks; the other sounds are compressed already.
    static bool compressible(const std::filesystem::path& path) {
        return lowercase(generic_text(path.extension())) == ".wav";
    }

    // The entry of the sound at `path`; from the previous project if it
    // isn't on the disk (by `archive_source` first, then by `wem_entry`);
    // empty if it is in neither.
    std::string source(const std::filesystem::path& path, const std::string& wem_entry,
                       const std::string& archive_source) {
        if (path.empty() && archive_source.empty()) {
            return {};
        }
        const std::pair key{path, archive_source};
        if (const auto known = sources_.find(key); known != sources_.end()) {
            return known->second;
        }
        std::string entry;
        std::error_code error;
        if (!path.empty() && std::filesystem::is_regular_file(path, error)) {
            entry = add_source(path, read_bytes(path));
        } else if (!archive_source.empty() && previous_ && previous_->contains(archive_source)) {
            entry = archive_source;
            carry(entry, compressible(path.empty() ? std::filesystem::path(entry) : path));
        } else if (const auto* record = previous_record(wem_entry)) {
            entry = record->source;
            carry(entry, compressible(path.empty() ? std::filesystem::path(entry) : path));
        } else if (!path.empty()) {
            missing_.push_back(path);
        }
        sources_.emplace(key, entry);
        return entry;
    }

private:
    std::string add_source(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
        std::string entry = std::format("sources/{}/{}", content_hash(bytes), generic_text(path.filename()));
        if (written_.insert(entry).second) {
            zip_.add(entry, bytes, compressible(path));
        }
        return entry;
    }

    const ChangeRecord* previous_record(const std::string& wem_entry) const {
        if (!previous_ || !previous_project_) {
            return nullptr;
        }
        const auto found = std::ranges::find_if(previous_project_->changes, [&](const ChangeRecord& record) {
            return record.wem == wem_entry && !record.source.empty();
        });
        return found == previous_project_->changes.end() ? nullptr : &*found;
    }

    ZipWriter& zip_;
    const ZipReader* previous_;
    const ModProject* previous_project_;
    std::vector<std::filesystem::path>& missing_;
    std::unordered_set<std::string> written_;
    std::map<std::pair<std::filesystem::path, std::string>, std::string> sources_;
};

void copy_structure(const Change& change, ChangeRecord& record) {
    static constexpr std::pair<StructureEdit, RecordKind> kKinds[] = {
        {StructureEdit::VariantAdded, RecordKind::VariantAdded},
        {StructureEdit::VariantRemoved, RecordKind::VariantRemoved},
        {StructureEdit::SwitchMoved, RecordKind::SwitchMoved},
        {StructureEdit::RuleCopied, RecordKind::RuleCopied},
        {StructureEdit::RuleRemoved, RecordKind::RuleRemoved},
        {StructureEdit::PathAdded, RecordKind::PathAdded},
        {StructureEdit::PathMoved, RecordKind::PathMoved},
        {StructureEdit::PathRemoved, RecordKind::PathRemoved},
        {StructureEdit::PropAdded, RecordKind::PropAdded},
        {StructureEdit::PropRemoved, RecordKind::PropRemoved},
        {StructureEdit::RangeAdded, RecordKind::RangeAdded},
        {StructureEdit::PointAdded, RecordKind::PointAdded},
        {StructureEdit::PointRemoved, RecordKind::PointRemoved},
        {StructureEdit::TrackChildAdded, RecordKind::TrackChildAdded},
        {StructureEdit::TrackChildRemoved, RecordKind::TrackChildRemoved},
        {StructureEdit::ChildMoved, RecordKind::ChildMoved},
        {StructureEdit::UnusedMediaRemoved, RecordKind::UnusedMediaRemoved},
        {StructureEdit::MatrixReverb, RecordKind::MatrixReverb},
        {StructureEdit::ReflectCurve, RecordKind::ReflectCurve},
    };
    record.kind = std::ranges::find(kKinds, change.structure, &std::pair<StructureEdit, RecordKind>::first)->second;
    record.container = change.container;
    record.object = change.object;
    record.media = change.media;
    record.language = change.location.language;
    record.like = change.like;
    record.switch_id = change.switch_id;
    record.from_switch = change.from_switch;
    record.from_container = change.from_container;
    record.rule = change.rule;
    record.keys = change.keys;
    record.from_keys = change.from_keys;
    record.index = change.index;
    switch (change.structure) {
        case StructureEdit::PropAdded:
        case StructureEdit::MatrixReverb:
            record.property = change.field_name;
            record.value = change.value;
            break;
        case StructureEdit::PropRemoved:
            record.property = change.field_name;
            break;
        case StructureEdit::RangeAdded:
            record.property = change.field_name;
            record.value = change.value;
            record.other_value = change.other_value;
            break;
        case StructureEdit::PointAdded:
            record.path = change.path;
            record.value = change.value;
            record.other_value = change.other_value;
            break;
        case StructureEdit::PointRemoved: record.path = change.path; break;
        case StructureEdit::ReflectCurve: record.reflect_points = change.reflect_points; break;
        default: break;
    }
    record.drop_references = change.drop_references;
    record.storage = change.storage;
}

// The record of a change; none for the fields changed with a .wem (they
// are changed again when it is replaced).
std::optional<ChangeRecord> record_of(const Workspace& workspace, const Change& change,
                                      const std::filesystem::path& game_folder, ArchiveContent& content) {
    if (change.kind == ChangeKind::Field && change.media_id != 0) {
        return std::nullopt;
    }
    ChangeRecord record;
    record.file = project_file_of(workspace, change.file, game_folder);
    switch (change.kind) {
        case ChangeKind::Media:
            record.kind = RecordKind::Media;
            record.media = change.location.id;
            record.language = change.location.language;
            record.original = content_hash(change.original);
            record.wem = content.wem(change.location.id, change.replacement);
            break;
        case ChangeKind::Field:
            record.kind = RecordKind::Field;
            record.path = change.path;
            record.block = change.block ? std::optional(change.block->offset) : std::nullopt;
            record.original_value = change.original_value;
            record.value = change.value;
            return record;
        case ChangeKind::Structure:
            copy_structure(change, record);
            if (change.structure != StructureEdit::VariantAdded) {
                return record;
            }
            record.wem = content.wem(change.media, change.replacement);
            if (change.added_media) {
                record.package = project_file_of(workspace, change.added_media->file, game_folder);
            }
            break;
    }
    record.source = content.source(change.source, record.wem, change.archive_source);
    record.source_path = change.source.empty() ? std::string() : generic_text(change.source);
    return record;
}

std::vector<ProjectFile> open_files(const Workspace& workspace, const std::filesystem::path& game_folder) {
    std::vector<ProjectFile> files;
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        files.push_back(project_file_of(workspace, {FileKind::Bank, i}, game_folder));
    }
    for (std::size_t i = 0; i < workspace.packages().size(); ++i) {
        files.push_back(project_file_of(workspace, {FileKind::Package, i}, game_folder));
    }
    for (std::size_t i = 0; i < workspace.media_files().size(); ++i) {
        files.push_back(project_file_of(workspace, {FileKind::Media, i}, game_folder));
    }
    return files;
}

}  // namespace

std::string content_hash(std::span<const std::uint8_t> bytes) {
    std::uint64_t hash = 0xCBF29CE484222325ULL;
    for (const std::uint8_t byte : bytes) {
        hash = (hash ^ byte) * 0x100000001B3ULL;
    }
    return std::format("{:016x}", hash);
}

std::string project_path_text(const std::filesystem::path& folder, const std::filesystem::path& project_file) {
    const auto relative = near_path(folder, project_file.parent_path(), kMaxFoldersUp);
    return generic_text(relative ? *relative : folder.lexically_normal());
}

std::filesystem::path project_path(std::string_view text, const std::filesystem::path& project_file) {
    const auto path = portable_path(text);
    return (is_portable_absolute(text) || path.is_absolute() ? path : project_file.parent_path() / path)
        .lexically_normal();
}

SaveOptions export_options(const ModProject& project) {
    SaveOptions options;
    options.target = project.export_in_place ? SaveTarget::InPlace : SaveTarget::ModFolder;
    options.folder = project.mod_folder;
    options.keep_structure = project.keep_structure;
    options.verify = project.verify_export;
    options.bank_header = project.bank_header;
    return options;
}

std::filesystem::path game_file_path(const std::filesystem::path& game_folder, const ProjectFile& file) {
    const auto path = portable_path(file.path);
    return (is_portable_absolute(file.path) || path.is_absolute() ? path : game_folder / path).lexically_normal();
}

std::filesystem::path common_folder(const Workspace& workspace) {
    std::optional<std::filesystem::path> common;
    const auto add = [&common](const std::filesystem::path& file) {
        const auto folder = file.parent_path().lexically_normal();
        if (!common) {
            common = folder;
            return;
        }
        std::filesystem::path shared;
        auto a = common->begin();
        auto b = folder.begin();
        for (; a != common->end() && b != folder.end() && *a == *b; ++a, ++b) {
            shared /= *a;
        }
        common = shared;
    };
    for (const auto& bank : workspace.banks()) {
        if (!bank.in_package) {
            add(bank.input.file);
        }
    }
    for (const auto& package : workspace.packages()) {
        add(package.input.file);
    }
    for (const auto& media : workspace.media_files()) {
        add(media.input.file);
    }
    return common.value_or(std::filesystem::path());
}

void save_mod_project(const Workspace& workspace, const ProjectSource& source, const std::filesystem::path& file,
                      std::vector<std::filesystem::path>& missing_sources) {
    ModProject project;
    project.game_folder = source.game_folder;
    project.mod_folder = source.export_options.folder;
    project.export_in_place = source.export_options.target == SaveTarget::InPlace;
    project.keep_structure = source.export_options.keep_structure;
    project.verify_export = source.export_options.verify;
    project.bank_header = source.export_options.bank_header;
    project.whole_folder = source.whole_folder;
    project.voice_language = source.voice_language;
    if (const auto& key = workspace.bank_options().xorpad) {
        project.xorpad = *key;
        project.xorpad_recovered = workspace.xorpad_recovered();
    }
    project.files = open_files(workspace, source.game_folder);
    const auto rebase_file = [&](const ProjectFile& f) {
        if (source.preserved_game_folder.empty() ||
            file_key(source.preserved_game_folder) == file_key(source.game_folder)) {
            return f;
        }
        ProjectFile rebased = f;
        rebased.path = game_path_text(game_file_path(source.preserved_game_folder, f), source.game_folder);
        return rebased;
    };
    for (const auto& preserved : source.preserved_files) {
        const auto rebased = rebase_file(preserved);
        if (std::ranges::find(project.files, rebased) == project.files.end()) {
            project.files.push_back(rebased);
        }
    }

    std::optional<ZipReader> previous;
    ModProject previous_project;
    std::error_code error;
    if (!source.previous.empty() && std::filesystem::is_regular_file(source.previous, error)) {
        previous.emplace(source.previous);
        previous_project = read_mod_project(*previous, source.previous);
    }
    ZipWriter zip(file);
    ArchiveContent content(zip, previous ? &*previous : nullptr, &previous_project, missing_sources);
    std::vector<ChangeRecord> applied_records;
    for (const auto& change : workspace.changes()) {
        if (auto record = record_of(workspace, change, source.game_folder, content)) {
            applied_records.push_back(std::move(*record));
        }
    }
    const auto append_preserved = [&](const PreservedChange& item) {
        ChangeRecord record = item.record;
        record.file = rebase_file(record.file);
        if (record.package) {
            record.package = rebase_file(*record.package);
        }
        content.carry(record.wem, false);
        const std::string src_hint = record.source_path.empty() ? record.source : record.source_path;
        content.carry(record.source, ArchiveContent::compressible(portable_path(src_hint)));
        project.changes.push_back(std::move(record));
    };
    std::vector<bool> emitted(source.preserved_changes.size(), false);
    for (std::size_t i = 0; i <= applied_records.size(); ++i) {
        for (std::size_t p = 0; p < source.preserved_changes.size(); ++p) {
            if (!emitted[p] && source.preserved_changes[p].after_applied == i) {
                append_preserved(source.preserved_changes[p]);
                emitted[p] = true;
            }
        }
        if (i < applied_records.size()) {
            project.changes.push_back(std::move(applied_records[i]));
        }
    }
    for (std::size_t p = 0; p < source.preserved_changes.size(); ++p) {
        if (!emitted[p]) {
            append_preserved(source.preserved_changes[p]);
        }
    }
    const std::string text = json::write(project_to_json(project, file));
    zip.add(kProjectEntry, std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()), true);
    previous.reset();  // closed before the new file takes the place of the old one
    zip.finish();
}

ModProject read_mod_project(const ZipReader& archive, const std::filesystem::path& file) {
    if (!archive.contains(kProjectEntry)) {
        throw std::runtime_error(std::format("{}: not a mod project", wwiser::path_to_utf8(file)));
    }
    const auto bytes = archive.read(kProjectEntry);
    return project_from_json(json::parse(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size())),
                             file);
}

std::optional<FileRef> find_project_file(const Workspace& workspace, const std::filesystem::path& game_folder,
                                         const ProjectFile& file) {
    const auto key = file_key(game_file_path(game_folder, file));
    const auto& packages = workspace.packages();
    if (file.bank != 0) {
        for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
            const auto& bank = workspace.banks()[i];
            const auto home = workspace.home_packed_bank(i);
            if (bank.in_package && home && file_key(packages[home->first].input.file) == key &&
                bank.root->id() == file.bank &&
                workspace.copy_language({{FileKind::Package, home->first}, 0, home->second}) == file.language) {
                return FileRef{FileKind::Bank, i};
            }
        }
        return std::nullopt;
    }
    for (std::size_t i = 0; i < workspace.banks().size(); ++i) {
        if (!workspace.banks()[i].in_package && file_key(workspace.banks()[i].input.file) == key) {
            return FileRef{FileKind::Bank, i};
        }
    }
    for (std::size_t i = 0; i < packages.size(); ++i) {
        if (file_key(packages[i].input.file) == key) {
            return FileRef{FileKind::Package, i};
        }
    }
    for (std::size_t i = 0; i < workspace.media_files().size(); ++i) {
        if (file_key(workspace.media_files()[i].input.file) == key) {
            return FileRef{FileKind::Media, i};
        }
    }
    return std::nullopt;
}

std::vector<InputFile> project_inputs(const ModProject& project) {
    std::vector<std::filesystem::path> paths;
    if (project.whole_folder) {
        paths.push_back(project.game_folder);
    }
    for (const auto& file : project.files) {
        // With the whole folder only the files added from elsewhere.
        if (file.bank == 0 &&
            (!project.whole_folder || is_portable_absolute(file.path) || portable_path(file.path).is_absolute())) {
            paths.push_back(game_file_path(project.game_folder, file));
        }
    }
    auto inputs = collect_inputs(paths);
    if (!project.whole_folder && !project.game_folder.empty()) {
        for (auto& input : inputs) {
            if (near_path(input.file, project.game_folder, 0)) {
                input.base = project.game_folder;
            }
        }
    }
    return inputs;
}

std::vector<PackedBankInput> missing_packed_banks(const Workspace& workspace, const ModProject& project) {
    std::vector<ProjectFile> wanted;
    for (const auto& file : project.files) {
        if (file.bank != 0 && std::ranges::find(wanted, file) == wanted.end()) {
            wanted.push_back(file);
        }
    }
    std::vector<PackedBankInput> inputs;
    for (const auto& file : wanted) {
        if (find_project_file(workspace, project.game_folder, file)) {
            continue;
        }
        const auto package = find_project_file(workspace, project.game_folder, {file.path});
        if (!package || package->kind != FileKind::Package) {
            continue;
        }
        for (const auto& entry : workspace.packages()[package->index].package->entries(wwiser::PackageTable::Banks)) {
            const auto entry_language = workspace.copy_language({*package, 0, entry.language_id});
            if (static_cast<std::int64_t>(entry.id) == file.bank && entry_language == file.language) {
                if (auto input = workspace.packed_bank_input(package->index, entry)) {
                    inputs.push_back(std::move(*input));
                }
            }
        }
    }
    return inputs;
}

}  // namespace wq
