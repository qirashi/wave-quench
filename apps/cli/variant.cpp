// wave-quench-cli variant: sounds added to a container, removed from it, and their weights.

#include "commands.h"
#include "common.h"

#include "core/files.h"
#include "core/variants.h"
#include "i18n/texts.h"

#include "audio/replacement.h"

#include <wwiser/errors.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>
#include <wwiser/references.h>

#include <algorithm>
#include <format>
#include <iostream>
#include <span>
#include <utility>

namespace wq::cli {

using wwiser::path_to_utf8;

namespace {

// Where added sounds go: the switch, the bank or the package.
wq::Workspace::VariantOptions variant_options(const wq::Workspace& workspace, const Options& options,
                                              const wwiser::Object& like) {
    wq::Workspace::VariantOptions result;
    result.switch_id = options.switch_id;
    if (options.stream) {
        // as the copied sound streams, or only from the package if it is kept in the bank
        result.storage = wq::storage_of(like) == wwiser::MediaStorage::Prefetch ? wwiser::MediaStorage::Prefetch
                                                                                : wwiser::MediaStorage::Streamed;
        result.package = workspace.stream_package(like);
        if (!result.package) {
            throw wwiser::Error(std::format("no package is loaded to stream {} from", *wwiser::Hierarchy::id(like)));
        }
    }
    return result;
}

void print_dropped(std::span<const wwiser::DroppedReference> dropped) {
    for (const auto& reference : dropped) {
        const bool kept = reference.fix == wwiser::ReferenceFix::Kept;
        std::cout << std::format("  {} {} ({})\n", kept ? "kept in" : "removed from", reference.object,
                                 reference.field);
    }
}

}  // namespace

// Sounds added to a Random/Sequence, Switch or Blend container, and sounds
// removed from it.
int variant(wq::Workspace& workspace, const Options& options) {
    if (options.output.empty() || !options.container ||
        (options.add.empty() && options.remove.empty() && options.weights.empty() && options.move_children.empty() &&
         options.move_switches.empty())) {
        return usage();
    }
    const bool need_sound_container =
        !options.add.empty() || !options.remove.empty() || !options.weights.empty() || !options.move_switches.empty();
    const auto container = [&]() -> const wwiser::Object& {
        const auto* object = workspace.hierarchy().object(*options.container);
        const bool valid = object && (need_sound_container ? wq::takes_sounds(*object) : wq::takes_children(*object));
        if (!valid) {
            throw wwiser::Error(std::format("{} isn't a loaded {} container", *options.container,
                                            need_sound_container ? "Random/Sequence, Switch or Blend"
                                                                 : "Random/Sequence, Switch, Blend or Actor-Mixer"));
        }
        return *object;
    };
    if (!options.move_switches.empty() && wq::container_kind(container()) != wq::ContainerKind::Switch) {
        throw wwiser::Error(std::format("{} isn't a Switch container", *options.container));
    }
    for (const auto child_id : options.move_children) {
        const auto* child = workspace.hierarchy().object(child_id);
        if (!child) {
            throw wwiser::Error(std::format("{} isn't loaded", child_id));
        }
        workspace.move_child(*child, container(), options.switch_id);
        std::cout << std::format("moved {} into {}\n", child_id, *options.container);
    }
    for (const auto& move : options.move_switches) {
        const auto* child = workspace.hierarchy().object(move.child);
        if (!child) {
            throw wwiser::Error(std::format("{} isn't loaded", move.child));
        }
        workspace.move_switch_child(container(), *child, move.from, move.to);
        std::cout << std::format("moved {} in {} from switch {} to {}\n", move.child, *options.container, move.from,
                                 move.to);
    }
    for (const auto& sound : options.add) {
        const auto* like = wq::variant_template(container());
        if (!like) {
            throw wwiser::Error(std::format("{} has no sound to copy", *options.container));
        }
        const auto media = wwiser::Hierarchy::sources(*like).front().source_id;
        auto data = wq::audio::replacement_wem(workspace, media, wq::read_bytes(sound), sound);
        std::cout << std::format("{}: {}\n", path_to_utf8(sound.filename()), wem_text(data));
        const auto like_id = wwiser::Hierarchy::id(*like).value_or(0);  // `like` is stale after the edit
        const auto id = workspace.add_variant(container(), *like, std::move(data), sound,
                                              variant_options(workspace, options, *like));
        std::cout << std::format("added sound {} (like {})\n", id, like_id);
    }
    for (const auto id : options.remove) {
        const auto* sound = workspace.hierarchy().object(id);
        if (!sound) {
            throw wwiser::Error(std::format("{} isn't loaded", id));
        }
        const auto dropped = workspace.remove_variant(container(), *sound, options.drop_references);
        std::cout << std::format("removed sound {}\n", id);
        print_dropped(dropped);
    }
    for (const auto& [sound, weight] : options.weights) {
        workspace.set_weight(container(), sound, weight);
        std::cout << std::format("weight of {}: {}\n", sound, weight);
    }
    if (!options.remove_unused_media.empty()) {
        const FileRef bank{FileKind::Bank, *workspace.bank_index(container().root())};
        const auto issues = workspace.check();
        for (const auto id : options.remove_unused_media) {
            const auto candidate = std::ranges::find_if(issues, [bank, id](const Issue& issue) {
                return issue.unused_media && issue.media == id && issue.unused_media->file == bank;
            });
            if (candidate == issues.end() || !workspace.remove_unused_media(bank, id)) {
                throw wwiser::Error(std::format(
                    "{}.wem: {}", id, i18n::text(i18n::Language::English, i18n::Text::ChangesMediaStillUsed)));
            }
            std::cout << i18n::format(i18n::Language::English, i18n::Text::ChangesUnusedMediaRemoved, id) << '\n';
        }
    }
    return save_changes(workspace, options);
}

}  // namespace wq::cli
