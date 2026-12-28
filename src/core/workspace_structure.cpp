// Workspace: sounds added to and removed from containers, music rules and
// decision tree paths.

#include "core/workspace.h"

#include "core/bank_view.h"
#include "core/curve_edit.h"
#include "core/decision_tree.h"
#include "core/effects.h"
#include "core/field_path.h"
#include "core/media.h"
#include "core/music_edit.h"
#include "core/prop_edit.h"

#include <wwiser/errors.h>
#include <wwiser/parser.h>
#include <wwiser/wem.h>

#include <algorithm>
#include <format>
#include <utility>

namespace wq {

using wwiser::LogLevel;
using wwiser::path_to_utf8;


std::size_t Workspace::bank_of(const wwiser::Object& object) const {
    const auto bank = bank_index(object.root());
    if (!bank) {
        throw wwiser::Error("the object isn't in a loaded bank");
    }
    return *bank;
}

// The bank before the change is kept as bytes: its tree is much bigger.
// Changes it cancels go with it (workspace_cancel.cpp).
void Workspace::replace_bank(std::size_t bank, std::unique_ptr<wwiser::Root> root, Change change) {
    change.kind = ChangeKind::Structure;
    change.file = {FileKind::Bank, bank};
    const EditStep step(history_);
    put_bank(bank, std::move(root), std::move(change));
    if (!drop_cancelled(bank)) {
        drop_undone(bank);
    }
    unsaved_ = true;
    reindex();
}

void Workspace::put_bank(std::size_t bank, std::unique_ptr<wwiser::Root> root, Change change) {
    auto& current = banks_.at(bank).root;
    record_reference_changes(*current, *root, change);
    change.bank_before = std::make_shared<wwiser::BankImage>(*current);
    change.streamed_before = !streamed_media(*current).empty();
    root->set_names(names_);
    current = std::move(root);
    insert_change(changes_.size(), std::move(change));
}

std::optional<std::size_t> Workspace::stream_package(const wwiser::Object& like) const {
    for (const auto& source : wwiser::Hierarchy::sources(like)) {
        for (const auto& copy : locate_media(source.source_id)) {
            if (copy.file.kind == FileKind::Package) {
                return copy.file.index;
            }
        }
    }
    const auto bank = bank_index(like.root());
    if (!bank) {
        return std::nullopt;
    }
    if (const auto packages = bank_packages(*bank); !packages.empty()) {
        return packages.front().index;
    }
    const auto stem = banks_[*bank].input.file.stem();
    for (std::size_t i = 0; i < packages_.size(); ++i) {
        if (packages_[i].input.file.stem() == stem) {
            return i;
        }
    }
    return std::nullopt;
}

// The language of the .wem of `like` in the package; "sfx" (0) without one.
std::uint32_t Workspace::stream_language(std::size_t package, const wwiser::Object& like) const {
    for (const auto& source : wwiser::Hierarchy::sources(like)) {
        for (const auto& copy : locate_media(source.source_id)) {
            if (copy.file == FileRef{FileKind::Package, package}) {
                return copy.language;
            }
        }
    }
    return 0;
}

// As much of the start as the bank keeps of the .wem of `like`, and at least
// the header (with the seek table) of the new one.
std::size_t Workspace::prefetch_size(const wwiser::Object& like, std::span<const std::uint8_t> wem) const {
    std::size_t size = 0;
    for (const auto& source : wwiser::Hierarchy::sources(like)) {
        for (const auto& copy : locate_media(source.source_id)) {
            if (copy.file.kind == FileKind::Bank && copy.prefetch) {
                size = std::max(size, copy.size);
            }
        }
    }
    if (const auto info = wwiser::read_wem_info(wem)) {
        size = std::max(size, info->data_offset);
    }
    return std::min(size, wem.size());
}

void Workspace::add_streamed_media(std::size_t package, Change& change, const wwiser::Object& like,
                                   std::span<const std::uint8_t> wem) {
    const auto language = stream_language(package, like);
    if (!packages_.at(package).package->add(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(change.media),
                                            {wem.begin(), wem.end()}, language)) {
        throw wwiser::Error(std::format("{} already has {}.wem", file_name({FileKind::Package, package}), change.media));
    }
    change.added_media = MediaLocation{{FileKind::Package, package}, change.media, language, wem.size(), false};
}

std::int64_t Workspace::add_variant(const wwiser::Object& container, const wwiser::Object& like,
                                    std::vector<std::uint8_t> wem, const std::filesystem::path& source,
                                    const VariantOptions& options) {
    const auto bank = bank_of(container);
    if (bank_of(like) != bank) {
        throw wwiser::Error("the sound isn't in the bank of the container");
    }
    // Free among every open file: the game loads them together.
    auto used = used_ids(roots());
    for (const auto& package : packages_) {
        for (const auto& entry : package.package->entries()) {
            used.insert(static_cast<std::int64_t>(entry.id));
        }
    }
    for (const auto& media : media_) {
        used.insert(media.id);
    }
    const auto container_id = wwiser::Hierarchy::id(container).value_or(0);
    const auto seed = std::format("{}/{}/{}", banks_[bank].root->bank_name(), container_id,
                                  path_to_utf8(source.filename()));
    NewVariant variant{container_id, wwiser::Hierarchy::id(like).value_or(0), 0, 0, wem};
    const auto pick = [&used](std::optional<std::int64_t> wanted, const std::string& id_seed) {
        const auto id = wanted && *wanted > 0 && !used.contains(*wanted) ? *wanted : free_id(used, id_seed);
        used.insert(id);
        return id;
    };
    variant.sound = pick(options.sound_id, seed + "/sound");
    variant.media = pick(options.media_id, seed + "/media");
    variant.storage = options.storage;
    variant.switch_id = options.switch_id;
    if (const auto info = wwiser::read_wem_info(wem)) {
        variant.codec_plugin = codec_plugin(info->format_tag);
    }
    const bool in_package = options.storage != wwiser::MediaStorage::Bank;
    if (in_package && !options.package) {
        throw wwiser::Error("a streamed sound needs a package to stream from");
    }
    if (options.storage == wwiser::MediaStorage::Prefetch) {
        variant.prefetch = prefetch_size(like, wem);
    }

    auto root = with_variant(*banks_[bank].root, variant);
    Change change;
    change.structure = StructureEdit::VariantAdded;
    change.container = container_id;
    change.object = variant.sound;
    change.media = variant.media;
    change.like = variant.like;
    change.storage = options.storage;
    change.switch_id = options.switch_id;
    change.source = source;
    change.archive_source = options.archive_source;
    if (in_package) {
        add_streamed_media(*options.package, change, like, wem);
    }
    const std::string place =
        in_package ? file_name({FileKind::Package, *options.package}) : file_name({FileKind::Bank, bank});
    change.replacement = std::move(wem);
    replace_bank(bank, std::move(root), std::move(change));
    log(LogLevel::Info, std::format("{}: sound {} with {}.wem in {} ({}) added to {}", file_name({FileKind::Bank, bank}),
                                    variant.sound, variant.media, place, path_to_utf8(source.filename()),
                                    container_id));
    return variant.sound;
}

std::vector<wwiser::DroppedReference> Workspace::remove_variant(const wwiser::Object& container, const wwiser::Object& sound,
                                                       bool drop_references) {
    const auto bank = bank_of(container);
    if (bank_of(sound) != bank) {
        throw wwiser::Error("the sound isn't in the bank of the container");
    }
    const auto container_id = wwiser::Hierarchy::id(container).value_or(0);
    const auto sound_id = wwiser::Hierarchy::id(sound).value_or(0);
    const auto sources = wwiser::Hierarchy::sources(sound);

    auto removed = without_variant(*banks_[bank].root, container_id, sound_id, drop_references);
    Change change;
    change.structure = StructureEdit::VariantRemoved;
    change.container = container_id;
    change.object = sound_id;
    change.media = sources.empty() ? 0 : sources.front().source_id;
    change.dropped = removed.references;
    change.drop_references = drop_references;
    replace_bank(bank, std::move(removed.bank), std::move(change));
    const auto changed = std::ranges::count_if(
        removed.references, [](const wwiser::DroppedReference& reference) { return reference.fix != wwiser::ReferenceFix::Kept; });
    log(LogLevel::Info, std::format("{}: sound {} removed from {}, other references removed: {}",
                                    file_name({FileKind::Bank, bank}), sound_id, container_id, changed));
    return removed.references;
}

bool Workspace::remove_unused_media(FileRef file, std::int64_t media, std::uint32_t language) {
    if (file.kind == FileKind::Media) {
        return false;
    }
    if (file.kind == FileKind::Package) {
        auto& package = *packages_.at(file.index).package;
        const auto id = static_cast<std::uint64_t>(media);
        const auto* entry = package.find(wwiser::PackageTable::Sounds, id, language);
        if (!entry || media_in_use(file, media, language)) {
            return false;
        }
        Change change;
        change.kind = ChangeKind::Structure;
        change.structure = StructureEdit::UnusedMediaRemoved;
        change.file = file;
        change.media = media;
        change.location = {file, media, language, static_cast<std::size_t>(entry->size)};
        change.original = package.bytes(*entry);
        change.package_block_size = entry->block_size;
        const EditStep step(history_);
        package.remove(wwiser::PackageTable::Sounds, id, language);
        insert_change(changes_.size(), std::move(change));
        unsaved_ = true;
        reindex();
        return true;
    }
    const auto& current = *banks_.at(file.index).root;
    const auto entries = wwiser::bank_media(current);
    const auto found = std::ranges::find(entries, media, &wwiser::BankMedia::id);
    if (found == entries.end() || media_in_use(file, media, 0)) {
        return false;
    }
    auto work = wwiser::rebuild(current);
    if (!wwiser::remove_media(*work, media)) {
        return false;
    }
    auto root = wwiser::rebuild(*work);
    if (root->error_count() > current.error_count()) {
        throw wwiser::Error(std::format("could not remove {}.wem from {}", media, current.filename()));
    }
    Change change;
    change.kind = ChangeKind::Structure;
    change.structure = StructureEdit::UnusedMediaRemoved;
    change.file = file;
    change.media = media;
    replace_bank(file.index, std::move(root), std::move(change));
    return true;
}

void Workspace::move_switch_child(const wwiser::Object& container, const wwiser::Object& child, std::int64_t from,
                                  std::int64_t to) {
    const auto bank = bank_of(container);
    if (bank_of(child) != bank) {
        throw wwiser::Error("the child isn't in the bank of the container");
    }
    const auto container_id = wwiser::Hierarchy::id(container).value_or(0);
    const auto child_id = wwiser::Hierarchy::id(child).value_or(0);
    auto moved = with_switch_moved(*banks_[bank].root, container_id, child_id, from, to);
    Change change;
    change.structure = StructureEdit::SwitchMoved;
    change.container = container_id;
    change.object = child_id;
    change.from_switch = from;
    change.switch_id = to;
    replace_bank(bank, std::move(moved), std::move(change));
    log(LogLevel::Info, std::format("{}: {} of {} moved from switch {} to {}", file_name({FileKind::Bank, bank}),
                                    child_id, container_id, from, to));
}

void Workspace::copy_music_rule(const wwiser::Object& container, std::size_t index) {
    const auto bank = bank_of(container);
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    Change change;
    change.structure = StructureEdit::RuleCopied;
    change.container = id;
    change.rule = index;
    replace_bank(bank, with_rule_copied(*banks_[bank].root, id, index), std::move(change));
    log(LogLevel::Info, std::format("{}: rule {} of {} copied", file_name({FileKind::Bank, bank}), index, id));
}

void Workspace::remove_music_rule(const wwiser::Object& container, std::size_t index) {
    const auto bank = bank_of(container);
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    Change change;
    change.structure = StructureEdit::RuleRemoved;
    change.container = id;
    change.rule = index;
    replace_bank(bank, without_rule(*banks_[bank].root, id, index), std::move(change));
    log(LogLevel::Info, std::format("{}: rule {} of {} removed", file_name({FileKind::Bank, bank}), index, id));
}

void Workspace::add_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& keys,
                               std::int64_t audio_node) {
    const auto bank = bank_of(container);
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    const auto tree = tree_with_path(read_decision_tree(initial_values(container)), keys, audio_node);
    Change change;
    change.structure = StructureEdit::PathAdded;
    change.container = id;
    change.object = audio_node;
    change.keys = keys;
    replace_bank(bank, with_decision_tree(*banks_[bank].root, id, tree), std::move(change));
    log(LogLevel::Info, std::format("{}: a path to {} added to {}", file_name({FileKind::Bank, bank}), audio_node, id));
}

void Workspace::move_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& from,
                                const std::vector<std::int64_t>& to) {
    const auto bank = bank_of(container);
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    const auto tree = tree_with_path_moved(read_decision_tree(initial_values(container)), from, to);
    Change change;
    change.structure = StructureEdit::PathMoved;
    change.container = id;
    change.from_keys = from;
    change.keys = to;
    replace_bank(bank, with_decision_tree(*banks_[bank].root, id, tree), std::move(change));
    log(LogLevel::Info, std::format("{}: a path of {} moved", file_name({FileKind::Bank, bank}), id));
}

void Workspace::remove_music_path(const wwiser::Object& container, const std::vector<std::int64_t>& keys) {
    const auto bank = bank_of(container);
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    const auto tree = tree_without_path(read_decision_tree(initial_values(container)), keys);
    Change change;
    change.structure = StructureEdit::PathRemoved;
    change.container = id;
    change.keys = keys;
    replace_bank(bank, with_decision_tree(*banks_[bank].root, id, tree), std::move(change));
    log(LogLevel::Info, std::format("{}: a path of {} removed", file_name({FileKind::Bank, bank}), id));
}

void Workspace::add_property(const wwiser::Object& object, std::string_view name, const wwiser::FieldValue& value) {
    const auto bank = bank_of(object);
    const auto id = wwiser::Hierarchy::id(object).value_or(0);
    Change change;
    change.structure = StructureEdit::PropAdded;
    change.container = id;
    change.field_name = std::string(name);
    change.value = value;
    replace_bank(bank, with_property(*banks_[bank].root, id, name, value), std::move(change));
    log(LogLevel::Info, std::format("{}: property {} = {} added to {}", file_name({FileKind::Bank, bank}), name,
                                    wwiser::python_str(value), id));
}

void Workspace::remove_property(const wwiser::Object& object, std::string_view name) {
    const auto bank = bank_of(object);
    const auto id = wwiser::Hierarchy::id(object).value_or(0);
    Change change;
    change.structure = StructureEdit::PropRemoved;
    change.container = id;
    change.field_name = std::string(name);
    replace_bank(bank, without_property(*banks_[bank].root, id, name), std::move(change));
    log(LogLevel::Info, std::format("{}: property {} removed from {}", file_name({FileKind::Bank, bank}), name, id));
}

void Workspace::set_matrix_reverb(const wwiser::Object& effect, std::string_view property, std::int64_t value) {
    const auto bank = bank_of(effect);
    auto root = with_matrix_reverb(effect, property, value);
    if (!root) {
        return;
    }
    Change change;
    change.structure = StructureEdit::MatrixReverb;
    change.container = wwiser::Hierarchy::id(effect).value_or(0);
    change.field_name = std::string(property);
    change.value = value;
    replace_bank(bank, std::move(root), std::move(change));
}

void Workspace::set_reflect_curve(const wwiser::Object& effect, std::uint16_t curve,
                                  std::span<const ReflectPoint> points) {
    const auto bank = bank_of(effect);
    auto root = with_reflect_curve(effect, curve, points);
    if (!root) {
        return;
    }
    Change change;
    change.structure = StructureEdit::ReflectCurve;
    change.container = wwiser::Hierarchy::id(effect).value_or(0);
    change.index = curve;
    change.reflect_points.assign(points.begin(), points.end());
    replace_bank(bank, std::move(root), std::move(change));
}

void Workspace::add_property_range(const wwiser::Object& object, std::string_view name, const wwiser::FieldValue& min,
                                   const wwiser::FieldValue& max) {
    const auto bank = bank_of(object);
    const auto id = wwiser::Hierarchy::id(object).value_or(0);
    Change change;
    change.structure = StructureEdit::RangeAdded;
    change.container = id;
    change.field_name = std::string(name);
    change.value = min;
    change.other_value = max;
    replace_bank(bank, with_property_range(*banks_[bank].root, id, name, min, max), std::move(change));
    log(LogLevel::Info, std::format("{}: range {}..{} of {} added to {}", file_name({FileKind::Bank, bank}),
                                    wwiser::python_str(min), wwiser::python_str(max), name, id));
}

bool Workspace::has_property_edit(const wwiser::Object& object, std::string_view name, StructureEdit edit) const {
    const auto bank = bank_index(object.root());
    const auto id = wwiser::Hierarchy::id(object);
    return bank && id && std::ranges::any_of(changes_, [&](const Change& change) {
               return change.kind == ChangeKind::Structure && change.structure == edit &&
                      change.file == FileRef{FileKind::Bank, *bank} && change.container == *id &&
                      change.field_name == name;
           });
}

void Workspace::add_curve_point(const wwiser::Field& count, std::size_t index, double x, double stored_y) {
    const auto bank = bank_index(count.root());
    if (!bank) {
        throw wwiser::Error("the curve isn't in a loaded bank");
    }
    Change change;
    change.structure = StructureEdit::PointAdded;
    change.path = field_path_of(count);
    change.container = change.path.object.value_or(0);
    change.index = index;
    change.value = x;
    change.other_value = stored_y;
    auto root = with_curve_point(*banks_[*bank].root, change.path, index, x, stored_y);
    const auto owner = change.container;
    replace_bank(*bank, std::move(root), std::move(change));
    log(LogLevel::Info,
        std::format("{}: a point at {} added to a curve of {}", file_name({FileKind::Bank, *bank}), x, owner));
}

void Workspace::remove_curve_point(const wwiser::Field& count, std::size_t index) {
    const auto bank = bank_index(count.root());
    if (!bank) {
        throw wwiser::Error("the curve isn't in a loaded bank");
    }
    Change change;
    change.structure = StructureEdit::PointRemoved;
    change.path = field_path_of(count);
    change.container = change.path.object.value_or(0);
    change.index = index;
    auto root = without_curve_point(*banks_[*bank].root, change.path, index);
    const auto owner = change.container;
    replace_bank(*bank, std::move(root), std::move(change));
    log(LogLevel::Info,
        std::format("{}: point {} of a curve of {} removed", file_name({FileKind::Bank, *bank}), index + 1, owner));
}

void Workspace::add_track_child(const wwiser::Object& container, std::size_t track, std::int64_t child) {
    const auto bank = bank_of(container);
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    // Taken out of the track before: back with its curve, in its place.
    std::optional<TrackChild> earlier;
    for (std::size_t i = changes_.size(); i-- > 0;) {
        const Change& removed = changes_[i];
        if (removed.kind == ChangeKind::Structure && removed.structure == StructureEdit::TrackChildRemoved &&
            removed.file == FileRef{FileKind::Bank, bank} && removed.container == id && removed.index == track &&
            removed.object == child) {
            earlier = track_child(*removed.bank_before->parse(), id, track, child);
            break;
        }
    }
    Change change;
    change.structure = StructureEdit::TrackChildAdded;
    change.container = id;
    change.object = child;
    change.index = track;
    replace_bank(bank, with_track_child(*banks_[bank].root, id, track, child, earlier ? &*earlier : nullptr),
                 std::move(change));
    log(LogLevel::Info,
        std::format("{}: track {} of {} plays {}", file_name({FileKind::Bank, bank}), track + 1, id, child));
}

void Workspace::remove_track_child(const wwiser::Object& container, std::size_t track, std::int64_t child) {
    const auto bank = bank_of(container);
    const auto id = wwiser::Hierarchy::id(container).value_or(0);
    Change change;
    change.structure = StructureEdit::TrackChildRemoved;
    change.container = id;
    change.object = child;
    change.index = track;
    replace_bank(bank, without_track_child(*banks_[bank].root, id, track, child), std::move(change));
    log(LogLevel::Info,
        std::format("{}: track {} of {} plays {} no more", file_name({FileKind::Bank, bank}), track + 1, id, child));
}

const wwiser::Object* Workspace::movable_parent(const wwiser::Object& child) const {
    const auto* parent = hierarchy().parent(child);
    if (parent && &parent->root() != &child.root()) {
        parent = hirc_object(child.root(), wwiser::Hierarchy::id(*parent).value_or(0));
    }
    return parent && takes_children(*parent) ? parent : nullptr;
}

void Workspace::move_child(const wwiser::Object& child, const wwiser::Object& to,
                           std::optional<std::int64_t> switch_id) {
    const auto bank = bank_of(to);
    if (bank_of(child) != bank) {
        throw wwiser::Error("the child isn't in the bank of the container");
    }
    const auto* from = movable_parent(child);
    if (!from) {
        throw wwiser::Error("the object isn't in a container of its bank");
    }
    Change change;
    change.structure = StructureEdit::ChildMoved;
    change.container = wwiser::Hierarchy::id(to).value_or(0);
    change.from_container = wwiser::Hierarchy::id(*from).value_or(0);
    change.object = wwiser::Hierarchy::id(child).value_or(0);
    change.switch_id = switch_id;
    const auto text = std::format("{}: {} moved from {} to {}", file_name({FileKind::Bank, bank}), change.object,
                                  change.from_container, change.container);
    replace_bank(
        bank, with_child_moved(*banks_[bank].root, change.from_container, change.container, change.object, switch_id),
        std::move(change));
    log(LogLevel::Info, text);
}

std::vector<wwiser::Reference> Workspace::references(std::int64_t id) const {
    return wwiser::references(roots(), id);
}


}  // namespace wq
