// Workspace: field edits, reverting changes and what the changes touch.

#include "core/workspace.h"

#include "core/media.h"

#include <wwiser/errors.h>

#include <algorithm>
#include <format>
#include <utility>

namespace wq {

namespace {

// The edit of that value: the field's own, or one in its bytes.
bool edits(const Change& change, const wwiser::Field& field, std::optional<std::size_t> offset) {
    if (change.kind != ChangeKind::Field || change.field != &field || change.block.has_value() != offset.has_value()) {
        return false;
    }
    return !offset || change.block->offset == *offset;
}

wwiser::FieldValue current_value(const wwiser::Field& field, const std::optional<BlockValue>& block) {
    return block ? read_block_value(field, *block) : field.value();
}

void write_value(wwiser::Field& field, const std::optional<BlockValue>& block, const wwiser::FieldValue& value) {
    if (block) {
        field.set_bytes(with_block_value(field, *block, value));
    } else {
        field.set_value(value);
    }
}

}  // namespace

void Workspace::record_field(wwiser::Field& field, wwiser::FieldValue value, std::int64_t media_id,
                             const std::optional<BlockValue>& block) {
    const auto bank = bank_index(field.root());
    if (!bank) {
        throw wwiser::Error("the field isn't in a loaded bank");
    }
    const std::optional<std::size_t> offset = block ? std::optional(block->offset) : std::nullopt;
    const auto existing =
        std::ranges::find_if(changes_, [&](const Change& change) { return edits(change, field, offset); });
    const auto original = existing != changes_.end() ? existing->original_value : current_value(field, block);
    write_value(field, block, value);
    if (block) {
        value = current_value(field, block);  // as stored: -96.3 comes back as a float
    }
    unsaved_ = true;
    if (existing != changes_.end()) {
        if (value == original) {
            changes_.erase(existing);
        } else {
            existing->value = std::move(value);
        }
    } else if (value != original) {
        Change change;
        change.kind = ChangeKind::Field;
        change.file = {FileKind::Bank, *bank};
        change.field = &field;
        change.original_value = original;
        change.value = std::move(value);
        change.media_id = media_id;
        change.block = block;
        changes_.push_back(std::move(change));
    }
}

void Workspace::set_field(wwiser::Field& field, wwiser::FieldValue value) {
    record_field(field, std::move(value), 0);
    reindex();
}

void Workspace::set_block_value(wwiser::Field& field, const BlockValue& at, wwiser::FieldValue value) {
    record_field(field, std::move(value), 0, at);
    reindex();
}

void Workspace::set_weight(const wwiser::Object& container, std::int64_t sound, double weight) {
    const auto weights = playlist_weights(container);
    const auto item = std::ranges::find(weights, sound, &PlaylistWeight::sound);
    if (item == weights.end()) {
        throw wwiser::Error(std::format("{} has no weight for {}", wwiser::Hierarchy::id(container).value_or(0), sound));
    }
    // The workspace owns the banks; the playlist only points into them.
    record_field(const_cast<wwiser::Field&>(*item->field), weight_value(*item->field, weight), 0);
    if (const auto flag = weight_flag_edit(container)) {
        record_field(const_cast<wwiser::Field&>(*flag->field), flag->value, 0);
    }
    reindex();
}

void Workspace::revert_change(std::size_t index) {
    const Change change = changes_.at(index);
    if (change.kind == ChangeKind::Structure) {
        banks_.at(change.file.index).root = change.bank_before;
        if (const auto& added = change.added_media) {
            packages_.at(added->file.index)
                .package->remove(wwiser::PackageTable::Sounds, static_cast<std::uint64_t>(added->id), added->language);
        }
    } else if (change.kind == ChangeKind::Field) {
        write_value(*change.field, change.block, change.original_value);
    } else if (change.file.kind == FileKind::Media) {
        media_.at(change.file.index).replacement.reset();
    } else {
        apply_media(change.location, change.original);
    }
    changes_.erase(changes_.begin() + static_cast<std::ptrdiff_t>(index));
    unsaved_ = true;
}

// Changes of a bank made before one of its structure changes are in the
// tree that change keeps: they wait for it. A structure change waits for
// every later change of its bank, whose fields are in its tree, and for the
// replacements of the .wem it added to a package.
std::vector<std::size_t> Workspace::blockers(std::size_t index) const {
    std::vector<std::size_t> found;
    const Change& change = changes_.at(index);
    if (change.file.kind != FileKind::Bank) {
        return found;
    }
    for (std::size_t later = index + 1; later < changes_.size(); ++later) {
        const Change& other = changes_[later];
        const bool same_bank = other.file == change.file &&
                               (other.kind == ChangeKind::Structure || change.kind == ChangeKind::Structure);
        const bool added_media =
            change.added_media && other.kind == ChangeKind::Media && other.location.id == change.added_media->id;
        if (same_bank || added_media) {
            found.push_back(later);
        }
    }
    return found;
}

std::optional<std::size_t> Workspace::revert_blocker(std::size_t change) const {
    const auto found = blockers(change);
    return found.empty() ? std::nullopt : std::optional(found.back());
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
    revert_change(index);
    if (media != 0 && !media_changed(media)) {
        revert_media(media);  // the music lengths set with it
        return;
    }
    reindex();
}

void Workspace::revert_media(std::int64_t id) {
    check_revert(linked_changes(id));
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

const Change* Workspace::field_change(const wwiser::Field& field) const {
    const auto it =
        std::ranges::find_if(changes_, [&field](const Change& change) { return edits(change, field, std::nullopt); });
    return it != changes_.end() ? &*it : nullptr;
}

const Change* Workspace::block_change(const wwiser::Field& field, std::size_t offset) const {
    const auto it = std::ranges::find_if(changes_, [&](const Change& change) { return edits(change, field, offset); });
    return it != changes_.end() ? &*it : nullptr;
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

std::vector<FileRef> Workspace::saved_files() const {
    auto files = changed_files();
    std::erase_if(files, [this](FileRef file) { return file.kind == FileKind::Bank && banks_[file.index].in_package; });
    return files;
}

std::vector<Issue> Workspace::check() const {
    std::vector<Issue> issues;
    for (std::size_t i = 0; i < changes_.size(); ++i) {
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
    }
    return issues;
}

// A streamed sound added to a bank whose loaded version streamed nothing.
// A game that opens the package of a bank only when SoundbanksInfo lists
// streamed files for it won't open one here, and the sound stays silent.
bool Workspace::first_streamed_in_bank(const Change& change) const {
    if (change.kind != ChangeKind::Structure || change.structure != StructureEdit::VariantAdded ||
        !change.added_media) {
        return false;
    }
    // the first structure change of the bank keeps the bank as it was loaded
    const auto first = std::ranges::find_if(changes_, [&change](const Change& other) {
        return other.kind == ChangeKind::Structure && other.file == change.file;
    });
    return first->bank_before && streamed_media(*first->bank_before).empty();
}


}  // namespace wq
