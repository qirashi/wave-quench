// Applying a mod project to the open files.

#include "core/mod_project.h"

#include "core/effects.h"
#include "core/loader.h"
#include "core/node_text.h"
#include "core/zip_archive.h"

#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>

#include <exception>
#include <format>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace wq {
namespace {

class ProjectApplier {
public:
    ProjectApplier(Workspace& workspace, const ModProject& project, const ZipReader& archive, const Reencode& reencode)
        : workspace_(workspace), project_(project), archive_(archive), reencode_(reencode) {
        build_file_index();
    }

    std::vector<ApplyResult> run() {
        const auto& records = project_.changes;
        for (std::size_t i = 0; i < records.size();) {
            if (records[i].kind != RecordKind::Media) {
                apply_guarded(i, i + 1);
                ++i;
                continue;
            }
            // Batch consecutive independent media replacements with one reindex at the end of the run.
            std::unordered_set<std::int64_t> seen_media;
            Workspace::BatchReindex batch(workspace_);
            while (i < records.size() && records[i].kind == RecordKind::Media) {
                const auto media = mapped_media(records[i].media);
                if (!seen_media.insert(media).second) {
                    break;  // flush pending reindex before replacing the same media ID again
                }
                std::size_t end = i + 1;
                // The copies of a .wem replaced together: its music length is fit once.
                while (end < records.size() && records[end].kind == RecordKind::Media &&
                       records[end].media == records[i].media && records[end].wem == records[i].wem) {
                    ++end;
                }
                apply_guarded(i, end);
                i = end;
            }
        }
        return std::move(results_);
    }

private:
    struct PackedFileKey {
        std::string package_key;
        std::int64_t bank = 0;
        std::uint32_t language = 0;

        bool operator==(const PackedFileKey&) const = default;
    };

    struct PackedFileKeyHash {
        std::size_t operator()(const PackedFileKey& k) const noexcept {
            const std::size_t h1 = std::hash<std::string>{}(k.package_key);
            const std::size_t h2 = std::hash<std::int64_t>{}(k.bank);
            const std::size_t h3 = std::hash<std::uint32_t>{}(k.language);
            return h1 ^ (h2 * 0x9e3779b97f4a7c15ULL + (h1 << 6) + (h1 >> 2)) ^ (h3 + 0x517cc1b727220a95ULL);
        }
    };

    void build_file_index() {
        const auto& packages = workspace_.packages();
        for (std::size_t i = 0; i < workspace_.banks().size(); ++i) {
            const auto& bank = workspace_.banks()[i];
            if (bank.in_package) {
                if (const auto home = workspace_.home_packed_bank(i)) {
                    const auto lang = workspace_.copy_language({{FileKind::Package, home->first}, 0, home->second});
                    packed_files_.try_emplace(
                        PackedFileKey{file_key(packages[home->first].input.file), bank.root->id().value_or(0), lang},
                        FileRef{FileKind::Bank, i});
                }
            } else {
                loose_files_.try_emplace(file_key(bank.input.file), FileRef{FileKind::Bank, i});
            }
        }
        for (std::size_t i = 0; i < packages.size(); ++i) {
            loose_files_.try_emplace(file_key(packages[i].input.file), FileRef{FileKind::Package, i});
        }
        for (std::size_t i = 0; i < workspace_.media_files().size(); ++i) {
            loose_files_.try_emplace(file_key(workspace_.media_files()[i].input.file), FileRef{FileKind::Media, i});
        }
    }

    struct Skip {
        ApplyReason reason;
    };

    void apply_guarded(std::size_t first, std::size_t end) {
        const std::size_t before = results_.size();
        try {
            if (project_.changes[first].kind == RecordKind::Media) {
                apply_media(first, end);
            } else {
                apply_one(first);
            }
        } catch (const Skip& skip) {
            results_.resize(before);
            for (std::size_t i = first; i < end; ++i) {
                results_.push_back({i, ApplyStatus::Skipped, skip.reason, {}});
            }
        } catch (const std::exception& e) {
            results_.resize(before);
            for (std::size_t i = first; i < end; ++i) {
                results_.push_back({i, ApplyStatus::Skipped, ApplyReason::Failed, e.what()});
            }
        }
    }

    std::int64_t mapped(std::int64_t id) const {
        const auto found = new_ids_.find(id);
        return found == new_ids_.end() ? id : found->second;
    }

    std::int64_t mapped_media(std::int64_t id) const {
        const auto found = new_media_ids_.find(id);
        return found == new_media_ids_.end() ? id : found->second;
    }

    FileRef file_of(const ProjectFile& file) const {
        const auto key = file_key(game_file_path(project_.game_folder, file));
        if (file.bank != 0) {
            const auto found = packed_files_.find(PackedFileKey{key, file.bank, file.language});
            if (found != packed_files_.end()) {
                return found->second;
            }
        } else {
            const auto found = loose_files_.find(key);
            if (found != loose_files_.end()) {
                return found->second;
            }
        }
        throw Skip{ApplyReason::FileMissing};
    }

    const wwiser::Root& bank_of(const ChangeRecord& record) const {
        const auto file = file_of(record.file);
        if (file.kind != FileKind::Bank) {
            throw Skip{ApplyReason::FileMissing};
        }
        return *workspace_.banks().at(file.index).root;
    }

    static const wwiser::Object& object_in(const wwiser::Root& bank, std::int64_t id) {
        const auto* object = hirc_object(bank, id);
        if (!object) {
            throw Skip{ApplyReason::ObjectMissing};
        }
        return *object;
    }

    // ------------------------------------------------------------ media

    MediaLocation copy_of(const ChangeRecord& record) const {
        const auto file = file_of(record.file);
        for (const auto& copy : workspace_.locate_media(mapped_media(record.media))) {
            if (copy.file == file && copy.language == record.language) {
                return copy;
            }
        }
        throw Skip{ApplyReason::ObjectMissing};
    }

    // The new .wem; made again from its sound if the game's original changed.
    std::vector<std::uint8_t> new_wem(const ChangeRecord& record, std::int64_t media, bool original_changed,
                                      ApplyReason& reason) const {
        auto wem = archive_.read(record.wem);
        if (!original_changed) {
            return wem;
        }
        reason = ApplyReason::OriginalChanged;
        const auto original = workspace_.preferred_copy(media);
        if (!reencode_ || record.source.empty() || !original) {
            return wem;
        }
        auto made = reencode_(workspace_.media_bytes(*original), archive_.read(record.source),
                              wwiser::utf8_to_path(record.source_path).filename());
        reason = ApplyReason::Reencoded;
        return made;
    }

    void apply_media(std::size_t first, std::size_t end) {
        const auto& records = project_.changes;
        std::vector<MediaLocation> copies;
        bool original_changed = false;
        for (std::size_t i = first; i < end; ++i) {
            copies.push_back(copy_of(records[i]));
            original_changed |= content_hash(workspace_.media_bytes(copies.back())) != records[i].original;
        }
        const auto media = mapped_media(records[first].media);
        ApplyReason reason = ApplyReason::None;
        auto wem = new_wem(records[first], media, original_changed, reason);
        std::vector<MediaReplacement> replacements;
        replacements.push_back({media,
                                std::move(wem),
                                wwiser::utf8_to_path(records[first].source_path),
                                {},
                                std::move(copies),
                                records[first].source});
        workspace_.replace_media(std::move(replacements));
        const auto status = reason == ApplyReason::None ? ApplyStatus::Applied : ApplyStatus::Warning;
        for (std::size_t i = first; i < end; ++i) {
            results_.push_back({i, status, reason, {}});
        }
    }

    // ------------------------------------------------------------ fields

    static BlockValue block_at(const wwiser::Field& field, std::size_t offset) {
        if (const auto* owner = field_owner(field)) {
            for (const auto& plugin_field : plugin_fields(*owner).fields) {
                if (plugin_field.field == &field && plugin_field.block && plugin_field.block->offset == offset) {
                    return *plugin_field.block;
                }
            }
        }
        throw Skip{ApplyReason::FieldMissing};
    }

    ApplyResult apply_field(std::size_t index) {
        const auto& record = project_.changes[index];
        if (!record.path || !record.value) {
            throw Skip{ApplyReason::FieldMissing};
        }
        auto path = *record.path;
        if (path.object) {
            path.object = mapped(*path.object);
        }
        const auto field = field_at(bank_of(record), path);
        if (!field) {
            throw Skip{ApplyReason::FieldMissing};
        }
        std::optional<BlockValue> at;
        if (record.block) {
            at = block_at(field.field(), *record.block);
        }
        const auto current = at ? read_block_value(field.field(), *at) : field.value();
        const bool same = record.original_value && current == *record.original_value;
        try {
            if (at) {
                workspace_.set_block_value(field.field(), *at, *record.value);
            } else {
                workspace_.set_field(field, *record.value);
            }
        } catch (const LayoutChangedError&) {
            throw Skip{ApplyReason::LayoutChanged};
        }
        return same ? ApplyResult{index} : ApplyResult{index, ApplyStatus::Warning, ApplyReason::OriginalChanged, {}};
    }

    // ------------------------------------------------------------ structure

    ApplyResult add_variant(std::size_t index) {
        const auto& record = project_.changes[index];
        const auto& bank = bank_of(record);
        Workspace::VariantOptions options;
        options.switch_id = record.switch_id;
        options.storage = record.storage;
        options.sound_id = record.object;
        options.media_id = record.media;
        options.archive_source = record.source;
        if (record.package) {
            const auto package = file_of(*record.package);
            if (package.kind != FileKind::Package) {
                throw Skip{ApplyReason::FileMissing};
            }
            options.package = package.index;
        }
        const auto sound =
            workspace_.add_variant(object_in(bank, mapped(record.container)), object_in(bank, mapped(record.like)),
                                   archive_.read(record.wem), wwiser::utf8_to_path(record.source_path), options);
        const auto media = workspace_.changes().back().media;
        const bool sound_changed = sound != record.object;
        const bool media_changed = media != record.media;
        if (sound_changed) {
            new_ids_[record.object] = sound;
        }
        if (media_changed) {
            new_media_ids_[record.media] = media;
        }
        if (!sound_changed && !media_changed) {
            return {index};
        }
        std::string detail;
        if (sound_changed) {
            detail = std::to_string(sound);
        }
        if (media_changed) {
            if (!detail.empty()) {
                detail += ", ";
            }
            detail += std::format("{}.wem", media);
        }
        return {index, ApplyStatus::Warning, ApplyReason::IdChanged, std::move(detail)};
    }

    // The field that counts the points of the curve of a record.
    const wwiser::Field& curve_count(const ChangeRecord& record) {
        if (!record.path) {
            throw Skip{ApplyReason::FieldMissing};
        }
        auto path = *record.path;
        if (path.object) {
            path.object = mapped(*path.object);
        }
        const auto field = field_at(bank_of(record), path);
        if (!field) {
            throw Skip{ApplyReason::FieldMissing};
        }
        return field.field();
    }

    static double number_of(const std::optional<wwiser::FieldValue>& value) {
        const auto number = value ? wwiser::as_number(*value) : std::nullopt;
        if (!number) {
            throw Skip{ApplyReason::FieldMissing};
        }
        return *number;
    }

    ApplyResult apply_structure(std::size_t index) {
        const auto& record = project_.changes[index];
        if (record.kind == RecordKind::UnusedMediaRemoved) {
            const auto file = file_of(record.file);
            if (file.kind == FileKind::Media) {
                throw Skip{ApplyReason::FileMissing};
            }
            const auto id = mapped_media(record.media);
            const auto copies = workspace_.locate_media(id);
            const bool present = std::ranges::any_of(copies, [&](const MediaLocation& copy) {
                return copy.file == file && (file.kind != FileKind::Package || copy.language == record.language);
            });
            if (!present) {
                throw Skip{ApplyReason::ObjectMissing};
            }
            if (!workspace_.remove_unused_media(file, id, record.language)) {
                throw Skip{ApplyReason::MediaStillUsed};
            }
            return {index};
        }
        const auto& bank = bank_of(record);
        const auto& container = object_in(bank, mapped(record.container));
        switch (record.kind) {
            case RecordKind::ReflectCurve:
                if (record.index > UINT16_MAX) {
                    throw Skip{ApplyReason::FieldMissing};
                }
                workspace_.set_reflect_curve(container, static_cast<std::uint16_t>(record.index),
                                             record.reflect_points);
                break;
            case RecordKind::MatrixReverb: {
                const auto* value = record.value ? std::get_if<std::int64_t>(&*record.value) : nullptr;
                if (!value) {
                    throw Skip{ApplyReason::FieldMissing};
                }
                workspace_.set_matrix_reverb(container, record.property, *value);
                break;
            }
            case RecordKind::VariantRemoved:
                workspace_.remove_variant(container, object_in(bank, mapped(record.object)), record.drop_references);
                break;
            case RecordKind::SwitchMoved:
                workspace_.move_switch_child(container, object_in(bank, mapped(record.object)), record.from_switch,
                                             record.switch_id.value_or(0));
                break;
            case RecordKind::RuleCopied: workspace_.copy_music_rule(container, record.rule); break;
            case RecordKind::RuleRemoved: workspace_.remove_music_rule(container, record.rule); break;
            case RecordKind::PathAdded: workspace_.add_music_path(container, record.keys, mapped(record.object)); break;
            case RecordKind::PathMoved: workspace_.move_music_path(container, record.from_keys, record.keys); break;
            case RecordKind::PathRemoved: workspace_.remove_music_path(container, record.keys); break;
            case RecordKind::PropAdded:
                if (!record.value) {
                    throw Skip{ApplyReason::FieldMissing};
                }
                workspace_.add_property(container, record.property, *record.value);
                break;
            case RecordKind::PropRemoved:
                workspace_.remove_property(container, record.property);
                break;
            case RecordKind::RangeAdded:
                if (!record.value || !record.other_value) {
                    throw Skip{ApplyReason::FieldMissing};
                }
                workspace_.add_property_range(container, record.property, *record.value, *record.other_value);
                break;
            case RecordKind::PointAdded:
                workspace_.add_curve_point(curve_count(record), record.index, number_of(record.value),
                                           number_of(record.other_value));
                break;
            case RecordKind::PointRemoved: workspace_.remove_curve_point(curve_count(record), record.index); break;
            case RecordKind::TrackChildAdded:
                workspace_.add_track_child(container, record.index, mapped(record.object));
                break;
            case RecordKind::TrackChildRemoved:
                workspace_.remove_track_child(container, record.index, mapped(record.object));
                break;
            case RecordKind::ChildMoved: {
                // Moved from where it is: in another version of the bank that may be another container.
                const auto& child = object_in(bank, mapped(record.object));
                const wwiser::Object* parent = workspace_.movable_parent(child);
                const bool same = parent && wwiser::Hierarchy::id(*parent) == mapped(record.from_container);
                workspace_.move_child(child, container, record.switch_id);
                if (!same) {
                    return {index, ApplyStatus::Warning, ApplyReason::OriginalChanged, {}};
                }
                break;
            }
            default: break;
        }
        return {index};
    }

    void apply_one(std::size_t index) {
        switch (project_.changes[index].kind) {
            case RecordKind::Field: results_.push_back(apply_field(index)); return;
            case RecordKind::VariantAdded: results_.push_back(add_variant(index)); return;
            default: results_.push_back(apply_structure(index)); return;
        }
    }

    Workspace& workspace_;
    const ModProject& project_;
    const ZipReader& archive_;
    const Reencode& reencode_;
    std::map<std::int64_t, std::int64_t> new_ids_;  // a sound added again under another id
    std::map<std::int64_t, std::int64_t> new_media_ids_;
    std::unordered_map<std::string, FileRef> loose_files_;
    std::unordered_map<PackedFileKey, FileRef, PackedFileKeyHash> packed_files_;
    std::vector<ApplyResult> results_;
};

}  // namespace

std::vector<ApplyResult> apply_mod_project(Workspace& workspace, const ModProject& project, const ZipReader& archive,
                                           const Reencode& reencode) {
    return ProjectApplier(workspace, project, archive, reencode).run();
}

}  // namespace wq
