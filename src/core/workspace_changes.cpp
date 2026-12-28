// Workspace: field edits, reverting changes, the undo history and what the
// changes touch.

#include "core/workspace.h"

#include "core/field_path.h"
#include "core/media.h"
#include "core/node_text.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/format.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <map>
#include <tuple>
#include <utility>

namespace wq {

namespace {

wwiser::FieldValue current_value(const wwiser::FieldRef& field, const std::optional<BlockValue>& block) {
    return block ? read_block_value(field.field(), *block) : field.value();
}

void write_value(const wwiser::FieldRef& field, const std::optional<BlockValue>& block,
                 const wwiser::FieldValue& value) {
    if (block) {
        field.field().set_bytes(with_block_value(field.field(), *block, value));
    } else {
        field.set_value(value);
    }
}

bool in_hirc_item(const wwiser::Node& node) {
    for (const wwiser::Node* up = &node; up; up = up->parent()) {
        const wwiser::Node* list = up->parent();
        if (up->kind() == wwiser::NodeKind::Object && list && list->kind() == wwiser::NodeKind::List &&
            list->name() == "listLoadedItem") {
            return true;
        }
    }
    return false;
}

// Whether the part of the bank `node` is in still reads as `before` (parse_part_again).
bool reads_like(const wwiser::Root& before, const wwiser::Node& node) {
    try {
        return wwiser::same_layout(before, *wwiser::parse_part_again(node));
    } catch (const wwiser::Error&) {
        return false;  // the bytes don't read cleanly now
    }
}

// A DIDX entry stays inside DATA: the links of the loaded banks read every
// .wem through it, a bank whose entry points outside can't be worked with.
void keep_media_inside(const wwiser::Field& field) {
    if (!media_entry_of(field)) {
        return;
    }
    try {
        wwiser::bank_media(field.root());
    } catch (const wwiser::Error& e) {
        throw MediaOutsideDataError(e.what());
    }
}

// Writes the value unless the object of the field would read as other fields then.
void write_keeping_layout(const wwiser::FieldRef& field, const std::optional<BlockValue>& block,
                          const wwiser::FieldValue& value) {
    const auto previous = current_value(field, block);
    if (!block && field.field().is_size()) {
        if (value == previous) {
            return;
        }
        throw LayoutChangedError(std::format("{} decides which fields are read after it", field.name()));
    }
    const wwiser::Root& root = field.field().root();
    const bool use_live_root = !in_hirc_item(field.field()) && root.removals().empty() && root.insertions().empty();
    const auto parsed_before = use_live_root ? nullptr : wwiser::parse_part_again(field.field());
    const wwiser::Root& before = use_live_root ? root : *parsed_before;
    write_value(field, block, value);
    bool same = false;
    try {
        same = reads_like(before, field.field());
        keep_media_inside(field.field());
    } catch (...) {
        write_value(field, block, previous);  // the bank can't be written with it: a DIDX entry outside DATA
        throw;
    }
    if (!same) {
        write_value(field, block, previous);
        throw LayoutChangedError(std::format("{} decides which fields are read after it", field.name()));
    }
}

bool same_block(const Change& change, std::optional<std::size_t> offset) {
    return change.block.has_value() == offset.has_value() && (!offset || change.block->offset == *offset);
}

// Audio routing is read from the fields. Only a bus's own OverrideBusId
// determines its place in the indexed bus tree.
bool is_routing_reference(const wwiser::FieldRef& field) {
    const auto* parent = field.field().parent();
    return parent &&
           ((parent->name() == "NodeBaseParams" && field.name() == "OverrideBusId") ||
            (parent->name() == "AuxParams" && (field.name() == "auxID" || field.name() == "reflectionsAuxBus")));
}

}  // namespace

// ---------------------------------------------------------------- the list of changes

// Every edit of the list goes through these three, so the history gets it.
void Workspace::insert_change(std::size_t index, Change change) {
    ++edit_count_;
    history_.record({index, std::nullopt, change});
    changes_.insert(changes_.begin() + static_cast<std::ptrdiff_t>(index), std::move(change));
}

void Workspace::erase_change(std::size_t index, Change before) {
    ++edit_count_;
    history_.record({index, std::move(before), std::nullopt});
    changes_.erase(changes_.begin() + static_cast<std::ptrdiff_t>(index));
}

void Workspace::update_change(std::size_t index, Change change) {
    ++edit_count_;
    history_.record({index, changes_.at(index), change});
    changes_[index] = std::move(change);
}

// The field changes of a bank before a structure change of it are in the
// bytes that change keeps: the tree they were made in is gone, so their
// addresses may name other fields now. Only the later ones are looked up.
template <class Match>
std::optional<std::size_t> Workspace::live_field_change(std::size_t bank, Match match) const {
    const FileRef file{FileKind::Bank, bank};
    for (std::size_t i = changes_.size(); i-- > 0;) {
        const Change& change = changes_[i];
        if (change.file != file) {
            continue;
        }
        if (change.kind == ChangeKind::Structure) {
            return std::nullopt;
        }
        if (change.kind == ChangeKind::Field && match(change)) {
            return i;
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------- field edits

void Workspace::record_field(const wwiser::FieldRef& field, wwiser::FieldValue value, std::int64_t media_id,
                             const std::optional<BlockValue>& block) {
    const auto bank = bank_index(field.field().root());
    if (!bank) {
        throw wwiser::Error("the field isn't in a loaded bank");
    }
    const std::optional<std::size_t> offset = block ? std::optional(block->offset) : std::nullopt;
    auto address = address_of(field);
    auto existing = live_field_change(*bank, [&](const Change& change) {
        return change.field == address && same_block(change, offset) && change.media_id == media_id;
    });
    if (existing && !blockers(*existing).empty()) {
        existing.reset();  // keep the earlier edit ordered before its cross-file blocker
    }
    const auto original = existing ? changes_[*existing].original_value : current_value(field, block);
    write_keeping_layout(field, block, value);
    if (block) {
        value = current_value(field, block);  // as stored: -96.3 comes back as a float
    }
    unsaved_ = true;
    if (existing) {
        if (value == original) {
            erase_change(*existing, changes_[*existing]);
        } else {
            Change updated = changes_[*existing];
            updated.value = std::move(value);
            record_field_reference_changes(field, original, updated);
            update_change(*existing, std::move(updated));
        }
    } else if (value != original) {
        Change change;
        change.kind = ChangeKind::Field;
        change.file = {FileKind::Bank, *bank};
        change.field = std::move(address);
        change.path = field_path_of(field);
        change.field_name = block ? block->name : std::string(field.name());
        if (const auto* owner = field_owner(field.field())) {
            change.owner = owner_text(*owner);
            change.owner_id = wwiser::Hierarchy::id(*owner);
        }
        change.original_value = original;
        change.value = std::move(value);
        change.media_id = media_id;
        change.block = block;
        record_field_reference_changes(field, original, change);
        insert_change(changes_.size(), std::move(change));
    }
}

void Workspace::set_field(const wwiser::FieldRef& field, wwiser::FieldValue value) {
    const EditStep step(history_);
    record_field(field, std::move(value), 0);
    if (!is_routing_reference(field)) {
        reindex();
    }
}

void Workspace::set_fields(std::span<const FieldSetting> settings) {
    const EditStep step(history_);
    try {
        for (const FieldSetting& setting : settings) {
            record_field(setting.field, setting.value, 0);
        }
    } catch (...) {
        reindex();  // the ones set stay
        throw;
    }
    reindex();
}

void Workspace::set_block_value(const wwiser::Field& field, const BlockValue& at, wwiser::FieldValue value) {
    const EditStep step(history_);
    record_field(field, std::move(value), 0, at);
    reindex();
}

void Workspace::set_weight(const wwiser::Object& container, std::int64_t sound, double weight) {
    const auto weights = playlist_weights(container);
    const auto item = std::ranges::find(weights, sound, &PlaylistWeight::sound);
    if (item == weights.end()) {
        throw wwiser::Error(std::format("{} has no weight for {}", wwiser::Hierarchy::id(container).value_or(0), sound));
    }
    const EditStep step(history_);
    record_field(*item->field, weight_value(*item->field, weight), 0);
    if (const auto flag = weight_flag_edit(container)) {
        record_field(*flag->field, flag->value, 0);
    }
    reindex();
}

// ---------------------------------------------------------------- switching the files

// The files as `to` has them instead of `from` (one of them is none, or
// both are the same change with other values): a field's value, the bytes
// of a copy of a .wem, the bank with or without a structure change.
void Workspace::switch_change(std::optional<Change>& from, std::optional<Change>& to) {
    const Change& change = to ? *to : *from;
    switch (change.kind) {
        case ChangeKind::Field: {
            const auto field = value_at(*banks_.at(change.file.index).root, change.field);
            if (!field) {
                throw wwiser::Error(std::format("{}: {} of {} isn't in the bank", file_name(change.file),
                                                change.field_name, change.owner));
            }
            write_value(field, change.block, to ? to->value : from->original_value);
            return;
        }
        case ChangeKind::Media:
            if (change.file.kind == FileKind::Media) {
                auto& media = media_.at(change.file.index);
                if (to) {
                    media.replacement = to->stored.get();
                } else {
                    media.replacement.reset();
                }
            } else {
                apply_media(change.location, to ? to->stored : from->original);
            }
            return;
        case ChangeKind::Structure: switch_structure(from, to); return;
    }
}

// Undone, a structure change keeps the bank with it as bytes, for redo.
void Workspace::switch_structure(std::optional<Change>& from, std::optional<Change>& to) {
    const Change& change = to ? *to : *from;
    if (change.file.kind == FileKind::Package) {
        auto& package = *packages_.at(change.file.index).package;
        const auto id = static_cast<std::uint64_t>(change.media);
        const auto language = change.location.language;
        const bool changed = to ? package.remove(wwiser::PackageTable::Sounds, id, language)
                                : package.add(wwiser::PackageTable::Sounds, id, change.original.get(), language,
                                              change.package_block_size);
        if (!changed) {
            throw wwiser::Error(std::format("{}: could not restore the change to {}.wem", file_name(change.file), id));
        }
        return;
    }
    auto& root = banks_.at(change.file.index).root;
    std::unique_ptr<wwiser::Root> bank;
    if (to) {
        if (!to->bank_after) {
            throw wwiser::Error(std::format("{}: the bank with the change is gone", file_name(change.file)));
        }
        bank = to->bank_after->parse();
        to->bank_after.reset();
    } else {
        from->bank_after = std::make_shared<wwiser::BankImage>(*root);
        bank = from->bank_before->parse();
    }
    bank->set_names(names_);
    root = std::move(bank);
    if (const auto& added = change.added_media) {
        auto& package = *packages_.at(added->file.index).package;
        const auto id = static_cast<std::uint64_t>(added->id);
        if (to) {
            package.add(wwiser::PackageTable::Sounds, id, change.replacement.get(), added->language);
        } else {
            package.remove(wwiser::PackageTable::Sounds, id, added->language);
        }
    }
}

void Workspace::apply_edit(std::optional<Change>& from, std::optional<Change>& to, std::size_t index) {
    switch_change(from, to);
    if (from && to) {
        changes_.at(index) = *to;
    } else if (to) {
        changes_.insert(changes_.begin() + static_cast<std::ptrdiff_t>(index), *to);
    } else {
        changes_.erase(changes_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

// ---------------------------------------------------------------- undo

std::optional<StepSummary> Workspace::undo() {
    auto step = history_.take_undo();
    if (!step) {
        return std::nullopt;
    }
    ++edit_count_;
    replay(*step, [this](ChangeEdit& edit) { apply_edit(edit.after, edit.before, edit.index); }, true);
    const StepSummary summary{step->structure(), step->container(), step->property_structure()};
    history_.add_redo(std::move(*step));
    return summary;
}

std::optional<StepSummary> Workspace::redo() {
    auto step = history_.take_redo();
    if (!step) {
        return std::nullopt;
    }
    ++edit_count_;
    replay(*step, [this](ChangeEdit& edit) { apply_edit(edit.before, edit.after, edit.index); }, false);
    const StepSummary summary{step->structure(), step->container(), step->property_structure()};
    history_.add_undo(std::move(*step));
    return summary;
}

// Undo goes through the edits from the last one. If one fails (a file it
// needs changed on disk), the changes and the files still agree, edit by
// edit, but no longer with the history: it is dropped.
template <class Apply>
void Workspace::replay(HistoryStep& step, Apply apply, bool backward) {
    try {
        if (backward) {
            std::for_each(step.edits.rbegin(), step.edits.rend(), apply);
        } else {
            std::ranges::for_each(step.edits, apply);
        }
    } catch (...) {
        history_.clear();
        unsaved_ = true;
        reindex();
        throw;
    }
    unsaved_ = true;
    reindex();
}

// ---------------------------------------------------------------- revert

void Workspace::revert_change(std::size_t index) {
    std::optional<Change> from = changes_.at(index);
    std::optional<Change> none;
    switch_change(from, none);
    erase_change(index, std::move(*from));
    unsaved_ = true;
}

// Changes of a bank made before one of its structure changes are in the
// bytes that change keeps: they wait for it. A structure change waits for
// every later change of its bank, which its bytes don't have, and for the
// replacements of the .wem it added to a package.
std::vector<std::size_t> Workspace::blockers(std::size_t index) const {
    std::vector<std::size_t> found;
    const Change& change = changes_.at(index);
    for (std::size_t later = index + 1; later < changes_.size(); ++later) {
        const Change& other = changes_[later];
        const bool same_bank = change.file.kind == FileKind::Bank && other.file == change.file &&
                               (other.kind == ChangeKind::Structure || change.kind == ChangeKind::Structure);
        const bool removed_media =
            other.kind == ChangeKind::Structure && other.structure == StructureEdit::UnusedMediaRemoved;
        const bool same_package_entry = change.file.kind == FileKind::Package && other.file == change.file &&
                                        (change.kind == ChangeKind::Structure || removed_media) &&
                                        other.location.id == change.location.id &&
                                        other.location.language == change.location.language;
        const bool is_source_field =
            other.kind == ChangeKind::Field &&
            (other.field_name == "sourceID" || other.field_name == "uFileID" || other.field_name == "sourceId");
        const bool added_media =
            change.added_media && ((other.kind == ChangeKind::Media && other.location.id == change.added_media->id) ||
                                   (removed_media && other.media == change.added_media->id) ||
                                   (is_source_field && (other.media_id == change.added_media->id ||
                                                        wwiser::as_int(other.value) == change.added_media->id)));
        const bool same_field = change.kind == ChangeKind::Field && other.kind == ChangeKind::Field &&
                                other.file == change.file && other.field == change.field &&
                                same_block(other, change.block ? std::optional(change.block->offset) : std::nullopt);
        const bool detached_media =
            removed_media && std::ranges::find(change.detached_media, other.media) != change.detached_media.end();
        const bool reused_package_entry =
            change.file.kind == FileKind::Package && change.kind == ChangeKind::Structure && other.added_media &&
            other.added_media->file == change.file && other.added_media->id == change.media &&
            other.added_media->language == change.location.language;
        if (same_bank || same_package_entry || added_media || same_field || detached_media || reused_package_entry) {
            found.push_back(later);
        }
    }
    return found;
}

std::optional<std::size_t> Workspace::revert_blocker(std::size_t change) const {
    const auto found = blockers(change);
    return found.empty() ? std::nullopt : std::optional(found.back());
}

std::vector<std::optional<std::size_t>> Workspace::revert_blockers() const {
    const std::size_t count = changes_.size();
    std::vector<std::optional<std::size_t>> result(count);
    if (count == 0) {
        return result;
    }
    using PkgEntryKey = std::tuple<std::size_t, std::int64_t, std::uint32_t>;
    using FieldKey = std::tuple<FileKind, std::size_t, std::vector<std::uint32_t>, std::optional<std::size_t>,
                                std::optional<std::size_t>>;
    const auto is_source_field = [](const Change& c) {
        return c.kind == ChangeKind::Field &&
               (c.field_name == "sourceID" || c.field_name == "uFileID" || c.field_name == "sourceId");
    };
    const auto update_max = [](std::optional<std::size_t>& slot, std::size_t candidate) {
        if (!slot || candidate > *slot) {
            slot = candidate;
        }
    };

    std::unordered_map<std::size_t, std::size_t> latest_bank_change;
    std::unordered_map<std::size_t, std::size_t> latest_bank_struct;
    std::map<PkgEntryKey, std::size_t> latest_pkg_entry;
    std::map<PkgEntryKey, std::size_t> latest_pkg_removed;
    std::map<PkgEntryKey, std::size_t> latest_added_pkg_entry;
    std::unordered_map<std::int64_t, std::size_t> latest_media_touch;
    std::unordered_map<std::int64_t, std::size_t> latest_removed_media;
    std::map<FieldKey, std::size_t> latest_field;

    for (std::size_t i = count; i-- > 0;) {
        const Change& change = changes_[i];
        std::optional<std::size_t> blocker;
        const bool removed_media =
            change.kind == ChangeKind::Structure && change.structure == StructureEdit::UnusedMediaRemoved;

        if (change.file.kind == FileKind::Bank) {
            const auto& table = change.kind == ChangeKind::Structure ? latest_bank_change : latest_bank_struct;
            if (const auto it = table.find(change.file.index); it != table.end()) {
                update_max(blocker, it->second);
            }
        }
        if (change.file.kind == FileKind::Package) {
            const PkgEntryKey entry_key{change.file.index, change.location.id, change.location.language};
            const auto& table = change.kind == ChangeKind::Structure ? latest_pkg_entry : latest_pkg_removed;
            if (const auto it = table.find(entry_key); it != table.end()) {
                update_max(blocker, it->second);
            }
            if (change.kind == ChangeKind::Structure) {
                const PkgEntryKey reused_key{change.file.index, change.media, change.location.language};
                if (const auto it = latest_added_pkg_entry.find(reused_key); it != latest_added_pkg_entry.end()) {
                    update_max(blocker, it->second);
                }
            }
        }
        if (change.added_media) {
            if (const auto it = latest_media_touch.find(change.added_media->id); it != latest_media_touch.end()) {
                update_max(blocker, it->second);
            }
        }
        if (change.kind == ChangeKind::Field) {
            const FieldKey key{change.file.kind, change.file.index, change.field.path, change.field.part,
                               change.block ? std::optional(change.block->offset) : std::nullopt};
            if (const auto it = latest_field.find(key); it != latest_field.end()) {
                update_max(blocker, it->second);
            }
        }
        for (const auto id : change.detached_media) {
            if (const auto it = latest_removed_media.find(id); it != latest_removed_media.end()) {
                update_max(blocker, it->second);
            }
        }
        result[i] = blocker;

        if (change.file.kind == FileKind::Bank) {
            latest_bank_change.try_emplace(change.file.index, i);
            if (change.kind == ChangeKind::Structure) {
                latest_bank_struct.try_emplace(change.file.index, i);
            }
        }
        if (change.file.kind == FileKind::Package) {
            const PkgEntryKey entry_key{change.file.index, change.location.id, change.location.language};
            latest_pkg_entry.try_emplace(entry_key, i);
            if (removed_media) {
                latest_pkg_removed.try_emplace(entry_key, i);
            }
        }
        if (change.added_media && change.added_media->file.kind == FileKind::Package) {
            const PkgEntryKey added_key{change.added_media->file.index, change.added_media->id,
                                        change.added_media->language};
            latest_added_pkg_entry.try_emplace(added_key, i);
        }
        if (change.kind == ChangeKind::Media) {
            latest_media_touch.try_emplace(change.location.id, i);
        }
        if (removed_media) {
            latest_media_touch.try_emplace(change.media, i);
            latest_removed_media.try_emplace(change.media, i);
        }
        if (is_source_field(change)) {
            latest_media_touch.try_emplace(change.media_id, i);
            if (const auto val = wwiser::as_int(change.value)) {
                latest_media_touch.try_emplace(*val, i);
            }
        }
        if (change.kind == ChangeKind::Field) {
            const FieldKey key{change.file.kind, change.file.index, change.field.path, change.field.part,
                               change.block ? std::optional(change.block->offset) : std::nullopt};
            latest_field.try_emplace(key, i);
        }
    }
    return result;
}

void Workspace::check_revert(std::span<const std::size_t> indices) const {
    for (const auto index : indices) {
        for (const auto blocker : blockers(index)) {
            if (std::ranges::find(indices, blocker) == indices.end()) {
                throw wwiser::Error(
                    std::format("{}: revert the later structure change first", file_name(changes_[index].file)));
            }
        }
    }
}

// The changes of a .wem: its copies and the music lengths set with it.
std::vector<std::size_t> Workspace::linked_changes(std::int64_t media) const {
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < changes_.size(); ++i) {
        const Change& change = changes_[i];
        if ((change.kind == ChangeKind::Media && change.location.id == media) ||
            (change.kind == ChangeKind::Field && change.media_id == media)) {
            indices.push_back(i);
        }
    }
    return indices;
}

void Workspace::revert(std::size_t index) {
    const Change& change = changes_.at(index);
    const std::int64_t media = change.kind == ChangeKind::Media ? change.location.id : 0;
    const auto copies = std::ranges::count_if(changes_, [media](const Change& other) {
        return other.kind == ChangeKind::Media && other.location.id == media;
    });
    std::vector<std::size_t> reverted{index};
    if (media != 0 && copies == 1) {
        reverted = linked_changes(media);  // the music lengths go with the last copy
    }
    check_revert(reverted);
    const EditStep step(history_);
    revert_change(index);
    if (media != 0 && !media_changed(media)) {
        revert_media(media);  // the music lengths set with it
        return;
    }
    reindex();
}

void Workspace::revert_media(std::int64_t id) {
    check_revert(linked_changes(id));
    const EditStep step(history_);
    for (std::size_t i = changes_.size(); i-- > 0;) {
        const Change& change = changes_[i];
        const bool media = change.kind == ChangeKind::Media && change.location.id == id;
        const bool linked = change.kind == ChangeKind::Field && change.media_id == id;
        if (media || linked) {
            revert_change(i);
        }
    }
    reindex();
}

// ---------------------------------------------------------------- what the changes touch

bool Workspace::media_changed(std::int64_t id) const {
    return std::ranges::any_of(changes_, [id](const Change& change) {
        return change.kind == ChangeKind::Media && change.location.id == id;
    });
}

bool Workspace::bank_changed(std::size_t bank) const {
    const FileRef file{FileKind::Bank, bank};
    return std::ranges::any_of(changes_, [file](const Change& change) { return change.file == file; });
}

bool Workspace::file_changed(FileRef file) const {
    const auto touches = [file](const Change& change) {
        return change.file == file || (change.added_media && change.added_media->file == file);
    };
    if (std::ranges::any_of(changes_, touches)) {
        return true;
    }
    return file.kind == FileKind::Package && std::ranges::any_of(packed_banks_, [&](const PackedBank& packed) {
               return packed.package == file.index && bank_changed(packed.bank);
           });
}

const Change* Workspace::value_change(const wwiser::FieldRef& field, std::optional<std::size_t> offset) const {
    const auto bank = bank_index(field.field().root());
    if (!bank) {
        return nullptr;
    }
    const auto& root = *banks_[*bank].root;
    const auto found = live_field_change(*bank, [&](const Change& change) {
        return same_block(change, offset) && value_at(root, change.field) == field;
    });
    return found ? &changes_[*found] : nullptr;
}

const Change* Workspace::field_change(const wwiser::FieldRef& field) const {
    return value_change(field, std::nullopt);
}

const Change* Workspace::block_change(const wwiser::Field& field, std::size_t offset) const {
    return value_change(field, offset);
}

std::vector<FileRef> Workspace::changed_files() const {
    std::vector<FileRef> files;
    const auto add = [&files](FileRef file) {
        if (std::ranges::find(files, file) == files.end()) {
            files.push_back(file);
        }
    };
    for (const auto& change : changes_) {
        add(change.file);
        if (change.added_media) {
            add(change.added_media->file);
        }
    }
    for (const auto& packed : packed_banks_) {
        if (bank_changed(packed.bank)) {
            add({FileKind::Package, packed.package});
        }
    }
    return files;
}

std::vector<PackedBankInput> Workspace::packed_bank_inputs(std::size_t package) const {
    std::vector<PackedBankInput> inputs;
    for (const auto& entry : packages_.at(package).package->entries(wwiser::PackageTable::Banks)) {
        if (auto input = packed_bank_input(package, entry)) {
            inputs.push_back(std::move(*input));
        }
    }
    return inputs;
}

std::vector<std::filesystem::path> Workspace::package_folders() const {
    std::vector<std::filesystem::path> folders;
    for (const auto& package : packages_) {
        auto folder = package.input.file.parent_path();
        if (std::ranges::find(folders, folder) == folders.end()) {
            folders.push_back(std::move(folder));
        }
    }
    return folders;
}

std::vector<FileRef> Workspace::saved_files(const SaveOptions& options) const {
    auto files = changed_files();
    std::erase_if(files, [this](FileRef file) { return file.kind == FileKind::Bank && banks_[file.index].in_package; });
    const auto mode = header_mode(options);
    if (mode == HeaderMode::Keep) {
        return files;
    }
    const auto add = [&files](FileRef file) {
        if (std::ranges::find(files, file) == files.end()) {
            files.push_back(file);
        }
    };
    const auto rekeyed = [&](std::span<const std::uint8_t> stored) {
        return !std::ranges::equal(header_key(mode, stored), stored);
    };
    for (std::size_t i = 0; i < banks_.size(); ++i) {
        if (!banks_[i].in_package && rekeyed(stored_key(i, banks_[i].written_key))) {
            add({FileKind::Bank, i});
        }
    }
    for (const auto& packed : packed_banks_) {
        if (rekeyed(stored_key(packed.bank, packed.written_key))) {
            add({FileKind::Package, packed.package});
        }
    }
    return files;
}

std::vector<Issue> Workspace::check(bool check_external) const {
    std::vector<Issue> issues;
    std::unordered_set<const wwiser::Node*> checked_media;
    for (std::size_t i = 0; i < changes_.size(); ++i) {
        check_media_field(changes_[i], i, checked_media, issues);
        check_outside_media(changes_[i], i, checked_media, issues);
        const auto found = check_change(changes_[i], i);
        issues.insert(issues.end(), found.begin(), found.end());
        if (changes_[i].kind == ChangeKind::Media && changes_[i].location.prefetch) {
            const auto copies = locate_media(changes_[i].location.id);
            const bool streamed = std::ranges::any_of(
                copies, [](const MediaLocation& copy) { return copy.file.kind != FileKind::Bank; });
            if (!streamed) {
                issues.push_back({IssueKind::StreamedPartMissing, i, std::nullopt, std::nullopt});
            }
        }
        if (first_streamed_in_bank(changes_[i])) {
            issues.push_back({IssueKind::FirstStreamedInBank, i, std::nullopt, std::nullopt});
        }
        if (unknown_value(changes_[i])) {
            issues.push_back({IssueKind::UnknownValue, i, std::nullopt, std::nullopt});
        }
    }
    check_references(issues, check_external);
    return issues;
}

// A field change of a DIDX entry or of an audio source: the .wem and the
// source still go together (media_checks.h). Each entry and source once.
void Workspace::check_media_field(const Change& change, std::size_t index,
                                  std::unordered_set<const wwiser::Node*>& checked, std::vector<Issue>& issues) const {
    if (change.kind != ChangeKind::Field || change.block) {
        return;
    }
    const auto& bank = *banks_.at(change.file.index).root;
    const auto field = field_at(bank, change.path);
    if (!field) {
        return;
    }
    if (const auto* entry = media_entry_of(field.field())) {
        if (!checked.insert(entry).second) {
            return;
        }
        // the sources that play it keep its size: a prefetched start may be shorter than the file
        const auto id = media_entry_id(*entry);
        const auto owners = media_owners(id);
        if (const auto problem = check_media_entry(bank, *entry, !owners.empty())) {
            issues.push_back(
                {problem->kind, index, std::nullopt, problem->wem, problem->media, problem->found, problem->expected});
            return;
        }
        check_media_sources(id, index, checked, issues);
    } else if (const auto source = source_of(field.field())) {
        check_media_source(*source, index, checked, issues);
    }
}

// A .wem replaced outside banks that no loaded bank keeps, against the
// in-memory and prefetched sources that play it from the file (a game that
// loads it itself, as Unreal's event packages do).
void Workspace::check_outside_media(const Change& change, std::size_t index,
                                    std::unordered_set<const wwiser::Node*>& checked,
                                    std::vector<Issue>& issues) const {
    if (change.kind == ChangeKind::Media && change.location.file.kind != FileKind::Bank &&
        !hierarchy().find_media(change.location.id)) {
        check_media_sources(change.location.id, index, checked, issues);
    }
}

void Workspace::check_media_sources(std::int64_t id, std::size_t index,
                                    std::unordered_set<const wwiser::Node*>& checked,
                                    std::vector<Issue>& issues) const {
    for (const auto* owner : media_owners(id)) {
        for (const auto& source : wwiser::Hierarchy::sources(*owner)) {
            if (source.source_id == id) {
                check_media_source(source, index, checked, issues);
            }
        }
    }
}

// A source and its .wem still go together (media_checks.h); each source once.
void Workspace::check_media_source(const wwiser::MediaRef& source, std::size_t index,
                                   std::unordered_set<const wwiser::Node*>& checked, std::vector<Issue>& issues) const {
    if (!checked.insert(source.source).second) {
        return;
    }
    const auto outside = streamed_copies(source);
    auto problem = check_source(source, hierarchy(), outside);
    if (!problem) {
        problem = check_streamed_source(source, outside);
    }
    if (problem) {
        issues.push_back({problem->kind, index, std::nullopt, problem->wem, problem->media, problem->found,
                          problem->expected, owner_text(*source.owner)});
    }
}

// The open streamed copies of a source's .wem, in the language of its bank
// if one is in it, else all of them.
std::vector<StreamedCopy> Workspace::streamed_copies(const wwiser::MediaRef& source) const {
    const auto language = bank_language(source.source->root());
    std::vector<MediaLocation> streamed;
    std::ranges::copy_if(locate_media(source.source_id), std::back_inserter(streamed),
                         [](const MediaLocation& copy) { return copy.file.kind != FileKind::Bank; });
    const bool in_language =
        std::ranges::any_of(streamed, [&](const MediaLocation& copy) { return copy_language(copy) == language; });
    std::vector<StreamedCopy> copies;
    for (const auto& location : streamed) {
        if (!in_language || copy_language(location) == language) {
            auto bytes = media_bytes(location);
            copies.push_back({bytes.size(), std::move(bytes)});
        }
    }
    return copies;
}

// Warn only if an edit replaces a known value with an unlisted one.
// Lookup tables are incomplete, so an unlisted original is valid evidence for this field.
bool Workspace::unknown_value(const Change& change) const {
    if (change.kind != ChangeKind::Field || change.block) {
        return false;
    }
    const auto field = field_at(*banks_.at(change.file.index).root, change.path);
    const auto* format = field ? field.formatter() : nullptr;
    const auto* table = format ? format->lookup_table() : nullptr;
    return table && table->name_of(change.original_value) && !table->name_of(change.value);
}

// A streamed sound added to a bank whose loaded version streamed nothing.
// A game that opens the package of a bank only when SoundbanksInfo lists
// streamed files for it won't open one here, and the sound stays silent.
bool Workspace::first_streamed_in_bank(const Change& change) const {
    if (change.kind != ChangeKind::Structure || change.structure != StructureEdit::VariantAdded ||
        !change.added_media) {
        return false;
    }
    // the first structure change of the bank was made on the bank as it was loaded
    const auto first = std::ranges::find_if(changes_, [&change](const Change& other) {
        return other.kind == ChangeKind::Structure && other.file == change.file;
    });
    return !first->streamed_before;
}

}  // namespace wq
