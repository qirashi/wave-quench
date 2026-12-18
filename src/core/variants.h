#pragma once

#include "core/bank_view.h"

#include <wwiser/bank_edit.h>
#include <wwiser/hierarchy.h>
#include <wwiser/node.h>
#include <wwiser/references.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_set>
#include <vector>

// Sounds of a container: a new one is a copy of a sound of the container
// (its settings) playing a new .wem, kept in the bank or streamed from a
// package; a removed one takes its .wem with it if nothing else of the bank
// plays it.
//
// - Random/Sequence: the sounds are variants, one plays each time.
// - Switch: the sounds of the current switch play together.
// - Blend: all sounds play together, layers crossfade them.
//
// An edit takes the bank and gives a new one, parsed again with the edit
// (wwiser::rebuild): the new objects are in its tree and can be edited, the
// pointers into the old one stay valid. The new bank must parse as cleanly
// as the old one, or the edit throws wwiser::Error.

namespace wq {

enum class ContainerKind : std::uint8_t { Random, Switch, Blend };

// Random/Sequence, Switch or Blend container.
std::optional<ContainerKind> container_kind(const wwiser::Object& object);
bool takes_sounds(const wwiser::Object& object);
// Objects of the container in its bank, in the order of its children.
std::vector<const wwiser::Object*> bank_children(const wwiser::Object& container);
// The sound new ones copy: the first child that is a sound playing a .wem,
// else the first such sound deeper (children of child containers).
const wwiser::Object* variant_template(const wwiser::Object& container);

// A switch of a Switch container and the children it plays (CAkSwitchPackage).
struct SwitchGroup {
    const wwiser::Field* field = nullptr;  // ulSwitchID: its name
    std::int64_t id = 0;
    std::vector<std::int64_t> nodes;
};
std::vector<SwitchGroup> switch_groups(const wwiser::Object& container);

// An item of the playlist of a Random/Sequence container: its sound and its
// weight, the share of the plays it gets in Random mode.
struct PlaylistWeight {
    std::int64_t sound = 0;
    const wwiser::Field* field = nullptr;  // "weight", "ucWeight" in v56 and earlier
    double weight = 0;                     // as Wwise shows it
};
// Empty for other objects.
std::vector<PlaylistWeight> playlist_weights(const wwiser::Object& container);
// The value of a weight field for a weight as Wwise shows it: the bank keeps
// it * 1000 (from 0.001 to 100), v56 and earlier as it is (from 1 to 100).
// Throws wwiser::Error outside that range.
wwiser::FieldValue weight_value(const wwiser::Field& field, double weight);

// Random mode plays by the weights only with _bIsUsingWeight on (a bit of
// byBitVector from v90). The authoring tool turns it on when the weights
// differ: the edit that makes it so, or nothing if it is so already.
std::optional<wwiser::FieldEdit> weight_flag_edit(const wwiser::Object& container);

// Ids of objects and .wem of the banks: a new id must not be among them,
// nor among the .wem of the packages (add them to the set).
std::unordered_set<std::int64_t> used_ids(std::span<const wwiser::Root* const> banks);
// A free id from the hash of `seed` (as ids are made from names): the
// same seed gives the same id while it's free. 30 bits, like the ids of
// objects and .wem in the game.
std::int64_t free_id(const std::unordered_set<std::int64_t>& used, std::string_view seed);

// How the sound plays its .wem now; where the .wem of a new sound is (a
// prefetched one has its start in the bank, the whole file in a package, as
// most streamed sounds of the games).
wwiser::MediaStorage storage_of(const wwiser::Object& sound);

struct NewVariant {
    std::int64_t container = 0;
    std::int64_t like = 0;   // a sound of the bank: the copy has its settings
    std::int64_t sound = 0;  // id of the copy
    std::int64_t media = 0;  // id of its .wem
    std::span<const std::uint8_t> wem;  // whole; a package gets it elsewhere
    wwiser::MediaStorage storage = wwiser::MediaStorage::Bank;
    std::size_t prefetch = 0;               // Prefetch: bytes of the start the bank keeps
    std::optional<std::int64_t> switch_id{};  // Switch: the switch that plays it
    std::optional<std::int64_t> codec_plugin{};  // of the .wem, when it isn't that of `like`
};

// The bank with the copy as one more child of the container: one more
// playlist item (with the weight of `like`) or playback settings for a
// switch (those of `like`), and a sound of the switch if one is set.
// Throws wwiser::Error if the bank has no such container, sound or switch,
// or the sound plays no .wem.
std::unique_ptr<wwiser::Root> with_variant(const wwiser::Root& bank, const NewVariant& variant);

// The bank with the child of the Switch container played by the switch
// `to` instead of `from` (0: by none, the child stays in the container).
// Throws wwiser::Error if the bank has no such container, child or switch.
std::unique_ptr<wwiser::Root> with_switch_moved(const wwiser::Root& bank, std::int64_t container, std::int64_t child,
                                                std::int64_t from, std::int64_t to);

// Objects a child can be moved between: Random/Sequence, Switch and Blend
// containers and actor-mixers.
bool takes_children(const wwiser::Object& object);
// A sound or container can go into any of them, an actor-mixer only into
// an actor-mixer, as the authoring tool allows.
bool may_hold(const wwiser::Object& parent, const wwiser::Object& child);

// The bank with the child of `from` (and its descendants) in `to`: out of
// the children, playlist, switches and layers of `from`, in the children of
// `to` with its playlist item (its weight in `from` if it had one there, else
// that of the first item of `to`) or switch settings, played by the switch
// `switch_id` of a Switch container if one is set. Its settings stay, so
// what it inherits now comes from `to`. Throws wwiser::Error if the bank has
// no such objects, the child isn't in `from`, is the last one of a
// container, `to` is the child or inside it, or can't hold it.
std::unique_ptr<wwiser::Root> with_child_moved(const wwiser::Root& bank, std::int64_t from, std::int64_t to,
                                               std::int64_t child, std::optional<std::int64_t> switch_id);

// Where a child is in a Random or Sequence container: the place of its
// playlist item and the avoid-repeat count of the container.
struct ChildPlace {
    std::size_t item = 0;
    std::int64_t avoid_repeat = 0;
};

// The place of the child in `container` of the bank, nullopt if the
// container isn't a Random or Sequence one or doesn't play the child.
std::optional<ChildPlace> child_place(const wwiser::Root& bank, std::int64_t container, std::int64_t child);

// The bank with the child moved back to that place in `container`: a child
// moved out and back is last in the playlist and the container may avoid
// fewer repeats. Throws wwiser::Error if the container doesn't play the child.
std::unique_ptr<wwiser::Root> with_child_at(const wwiser::Root& bank, std::int64_t container, std::int64_t child,
                                            const ChildPlace& place);

struct RemovedVariant {
    std::unique_ptr<wwiser::Root> bank;
    std::vector<wwiser::DroppedReference> references;  // of other objects, if they were dropped
};

// The object and its descendants of the bank (children of children...).
std::vector<std::int64_t> subtree(const wwiser::Root& bank, std::int64_t id);

// The bank without the child, and without its descendants if it is a
// container: out of the container (children, playlist, switches, layers),
// their .wem removed from the bank unless another source of the bank plays
// them. With `drop_references` the other objects of the bank lose their
// references to them too (drop_references). Throws wwiser::Error if it
// isn't a child of the container, or the last one.
RemovedVariant without_variant(const wwiser::Root& bank, std::int64_t container, std::int64_t sound,
                               bool drop_references);

}  // namespace wq
