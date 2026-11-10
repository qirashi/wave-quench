#include "core/variants.h"

#include "core/bank_view.h"
#include "core/media.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <format>
#include <string>
#include <unordered_map>

namespace wq {
namespace {

constexpr std::int64_t kIdMask = 0x3FFFFFFF;
constexpr std::int64_t kPrefetchBit = 0x02;     // uSourceBits/bPrefetch
constexpr std::int64_t kDefaultWeight = 50000;  // a playlist item without a neighbour to copy
constexpr double kWeightScale = 1000;           // "weight" keeps the weight Wwise shows * 1000
constexpr double kMaxWeight = 100;

std::vector<std::int64_t> child_ids(const wwiser::Object& container) {
    const wwiser::Object* children = wwiser::find_object(container, "Children");
    return children ? NodeView(children).integers("ulChildID") : std::vector<std::int64_t>{};
}

std::unordered_map<std::int64_t, const wwiser::Object*> objects_by_id(const wwiser::Root& bank) {
    std::unordered_map<std::int64_t, const wwiser::Object*> objects;
    for (const auto* object : hirc_items(bank)) {
        if (const auto id = wwiser::Hierarchy::id(*object)) {
            objects.emplace(*id, object);
        }
    }
    return objects;
}

wwiser::List* find_list(wwiser::Node& node, std::string_view name) {
    for (const auto& child : node.children()) {
        if (child->kind() == wwiser::NodeKind::List && child->name() == name) {
            return static_cast<wwiser::List*>(child.get());
        }
        if (wwiser::List* found = find_list(*child, name)) {
            return found;
        }
    }
    return nullptr;
}

// The items of a list, to edit.
std::vector<wwiser::Object*> list_items(wwiser::List& list) {
    std::vector<wwiser::Object*> items;
    for (const auto& child : list.children()) {
        if (child->kind() == wwiser::NodeKind::Object) {
            items.push_back(static_cast<wwiser::Object*>(child.get()));
        }
    }
    return items;
}

wwiser::Object& find_object(wwiser::Root& bank, std::int64_t id, std::string_view kind) {
    wwiser::Object* object = wwiser::find_hirc_object(bank, id);
    if (!object || object->name() != kind) {
        throw wwiser::Error(std::format("{} has no {} {}", bank.filename(), kind, id));
    }
    return *object;
}

wwiser::Object& find_container(wwiser::Root& bank, std::int64_t id) {
    wwiser::Object* object = wwiser::find_hirc_object(bank, id);
    if (!object || !container_kind(*object)) {
        throw wwiser::Error(std::format("{} has no Random, Switch or Blend container {}", bank.filename(), id));
    }
    return *object;
}

void check_child(const wwiser::Object& container, std::int64_t sound) {
    const auto children = child_ids(container);
    if (std::ranges::find(children, sound) == children.end()) {
        throw wwiser::Error(std::format("{} isn't a child of {}", sound, *wwiser::Hierarchy::id(container)));
    }
}

std::uint32_t id_key(std::int64_t id) noexcept {
    return static_cast<std::uint32_t>(id);  // the engine compares ids as unsigned
}

// The first field (an id) of a copied item, in the bank's byte order.
void put_id(const wwiser::Root& bank, std::vector<std::uint8_t>& bytes, std::int64_t id) {
    const auto encoded = wwiser::encode_field(bank, wwiser::FieldType::Tid, id);
    std::ranges::copy(encoded, bytes.begin());
}

// Bytes of the item of `like` (the first item if it has none) with `id`.
std::optional<std::vector<std::uint8_t>> copied_item(const wwiser::Root& bank, std::span<wwiser::Object* const> items,
                                                     std::string_view id_name, std::int64_t like, std::int64_t id) {
    if (items.empty()) {
        return std::nullopt;
    }
    const auto own = std::ranges::find_if(
        items, [&](const wwiser::Object* item) { return NodeView(item).integer_or(id_name, 0) == like; });
    auto bytes = wwiser::node_bytes(own != items.end() ? **own : *items.front());
    put_id(bank, bytes, id);
    return bytes;
}

void add_playlist_item(wwiser::Object& container, std::int64_t like, std::int64_t sound) {
    wwiser::List* list = find_list(container, "pItems");
    if (!list) {
        throw wwiser::Error(std::format("{} has no playlist", *wwiser::Hierarchy::id(container)));
    }
    const wwiser::Root& bank = container.root();
    const auto items = list_items(*list);
    auto bytes = copied_item(bank, items, "ulPlayID", like, sound);
    if (!bytes) {  // ulPlayID, weight
        bytes = wwiser::encode_field(bank, wwiser::FieldType::Tid, sound);
        const auto weight = bank.version() <= 56 ? wwiser::encode_field(bank, wwiser::FieldType::U8, 50)
                                                 : wwiser::encode_field(bank, wwiser::FieldType::S32, kDefaultWeight);
        bytes->insert(bytes->end(), weight.begin(), weight.end());
    }
    wwiser::insert_item(*list, items.size(), std::move(*bytes));  // played last in a sequence
}

// Playback settings of a switch child, copied from `like` or another child;
// kept sorted by id. Without any to copy the child gets the defaults.
void add_switch_params(wwiser::Object& container, std::int64_t like, std::int64_t sound) {
    wwiser::List* list = find_list(container, "rParams");
    if (!list) {
        return;
    }
    const auto items = list_items(*list);
    auto bytes = copied_item(container.root(), items, "ulNodeID", like, sound);
    if (!bytes) {
        return;
    }
    const auto next = std::ranges::find_if(items, [sound](const wwiser::Object* item) {
        return id_key(NodeView(item).integer_or("ulNodeID", 0)) > id_key(sound);
    });
    wwiser::insert_item(*list, static_cast<std::size_t>(next - items.begin()), std::move(*bytes));
}

// One more NodeID in the package of the switch.
void add_switch_node(wwiser::Object& container, std::int64_t switch_id, std::int64_t sound) {
    wwiser::List* list = find_list(container, "SwitchList");
    wwiser::Object* package = nullptr;
    for (wwiser::Object* item : list ? list_items(*list) : std::vector<wwiser::Object*>{}) {
        if (NodeView(item).integer_or("ulSwitchID", -1) == switch_id) {
            package = item;
        }
    }
    wwiser::Field* count = package ? wwiser::find_field(*package, "ulNumItems") : nullptr;
    wwiser::Object* nodes = package ? wwiser::find_object(*package, "NodeList") : nullptr;
    if (!count || !nodes) {
        throw wwiser::Error(std::format("{} has no switch {}", *wwiser::Hierarchy::id(container), switch_id));
    }
    const auto stored = wwiser::find_fields(*nodes, "NodeID");
    const wwiser::Field& last = stored.empty() ? *count : *stored.back();
    wwiser::Root& bank = container.root();
    bank.insert_bytes(*last.offset() + last.size(), *nodes, wwiser::encode_field(bank, wwiser::FieldType::Tid, sound),
                      "NodeID");
    count->set_value(count->int_value() + 1);
}

void set_field(wwiser::Object& object, std::string_view name, std::int64_t value) {
    if (wwiser::Field* field = wwiser::find_field(object, name)) {
        field->set_value(value);
    }
}

// AkBank::AKBKSourceType (wwiser::media_storage): the order changed after v89.
std::int64_t stream_type(std::uint32_t version, VariantStorage storage) {
    switch (storage) {
        case VariantStorage::Bank: return 0;
        case VariantStorage::Prefetch: return version <= 89 ? 2 : 1;
        case VariantStorage::Streamed: return version <= 89 ? 1 : 2;
    }
    return 0;
}

// The copy plays its own .wem. The bank keeps the whole file or its start
// (uInMemoryMediaSize); a streamed one has the size of the whole file, the
// game reads it from the package.
void play_new_media(wwiser::Object& sound, const NewVariant& variant) {
    wwiser::Object* source = wwiser::find_object(sound, "AkBankSourceData");
    if (!source) {
        throw wwiser::Error(std::format("{} has no source", *wwiser::Hierarchy::id(sound)));
    }
    const bool prefetch = variant.storage == VariantStorage::Prefetch;
    set_field(*source, "StreamType", stream_type(sound.root().version(), variant.storage));
    set_field(*source, "sourceID", variant.media);
    set_field(*source, "uFileID", variant.media);  // older banks
    set_field(*source, "uInMemoryMediaSize", static_cast<std::int64_t>(prefetch ? variant.prefetch : variant.wem.size()));
    if (wwiser::Field* bits = wwiser::find_field(*source, "uSourceBits"); bits && !prefetch) {
        bits->set_value(bits->int_value() & ~kPrefetchBit);
    }
}

// The .wem the bank keeps for the new sound.
std::span<const std::uint8_t> bank_part(const NewVariant& variant) {
    switch (variant.storage) {
        case VariantStorage::Bank: return variant.wem;
        case VariantStorage::Prefetch: return variant.wem.first(std::min(variant.prefetch, variant.wem.size()));
        case VariantStorage::Streamed: return {};
    }
    return {};
}

// With fewer variants the engine can't avoid repeating as many.
void fit_avoid_repeat(wwiser::Object& container) {
    wwiser::Field* avoid = wwiser::find_field(container, "wAvoidRepeatCount");
    const auto children = static_cast<std::int64_t>(child_ids(container).size());
    if (avoid && avoid->int_value() >= children) {
        avoid->set_value(std::max<std::int64_t>(children - 1, 0));
    }
}

std::vector<std::int64_t> source_ids(const wwiser::Object& object) {
    std::vector<std::int64_t> ids;
    for (const auto& source : wwiser::Hierarchy::sources(object)) {
        ids.push_back(source.source_id);
    }
    return ids;
}

bool played_in(const wwiser::Root& bank, std::int64_t media) {
    return std::ranges::any_of(hirc_items(bank), [media](const wwiser::Object* object) {
        const auto ids = source_ids(*object);
        return std::ranges::find(ids, media) != ids.end();
    });
}

// An edit must not break parsing: a wrong size or count shows up as errors.
void check_parsed(const wwiser::Root& before, const wwiser::Root& after) {
    if (after.error_count() > before.error_count() || after.skip_count() > before.skip_count()) {
        throw wwiser::Error(std::format("{}: the edited bank doesn't parse cleanly ({} errors, {} skipped)",
                                        before.filename(), after.error_count(), after.skip_count()));
    }
}

bool plays_wem(const wwiser::Object& object) {
    return object.name() == "CAkSound" && !source_ids(object).empty();
}

}  // namespace

std::optional<ContainerKind> container_kind(const wwiser::Object& object) {
    const std::string_view name = object.name();
    if (name == "CAkRanSeqCntr") {
        return ContainerKind::Random;
    }
    if (name == "CAkSwitchCntr") {
        return ContainerKind::Switch;
    }
    if (name == "CAkLayerCntr") {
        return ContainerKind::Blend;
    }
    return std::nullopt;
}

VariantStorage storage_of(const wwiser::Object& sound) {
    const auto sources = wwiser::Hierarchy::sources(sound);
    if (sources.empty()) {
        return VariantStorage::Bank;
    }
    switch (sources.front().storage) {
        case wwiser::MediaStorage::Bank: return VariantStorage::Bank;
        case wwiser::MediaStorage::Prefetch: return VariantStorage::Prefetch;
        case wwiser::MediaStorage::Streamed: return VariantStorage::Streamed;
    }
    return VariantStorage::Bank;
}

bool takes_sounds(const wwiser::Object& object) {
    return container_kind(object).has_value();
}

std::vector<const wwiser::Object*> bank_children(const wwiser::Object& container) {
    const auto objects = objects_by_id(container.root());
    std::vector<const wwiser::Object*> children;
    for (const auto id : child_ids(container)) {
        if (const auto it = objects.find(id); it != objects.end()) {
            children.push_back(it->second);
        }
    }
    return children;
}

const wwiser::Object* variant_template(const wwiser::Object& container) {
    const auto objects = objects_by_id(container.root());
    std::deque<const wwiser::Object*> queue{&container};
    std::unordered_set<const wwiser::Object*> visited{&container};
    while (!queue.empty()) {  // breadth first: the closest sound
        const wwiser::Object* parent = queue.front();
        queue.pop_front();
        for (const auto id : child_ids(*parent)) {
            const auto it = objects.find(id);
            if (it == objects.end() || !visited.insert(it->second).second) {
                continue;
            }
            if (plays_wem(*it->second)) {
                return it->second;
            }
            queue.push_back(it->second);
        }
    }
    return nullptr;
}

std::vector<SwitchGroup> switch_groups(const wwiser::Object& container) {
    std::vector<SwitchGroup> groups;
    const wwiser::Node* list = NodeView(wwiser::find_object(container, "SwitchCntrInitialValues")).list("SwitchList").node();
    for (const auto& package : NodeView(list).items()) {
        const wwiser::Field* field = package.field("ulSwitchID");
        if (!field) {
            continue;
        }
        groups.push_back({field, field->int_value(), package.object("NodeList").integers("NodeID")});
    }
    return groups;
}

std::vector<PlaylistWeight> playlist_weights(const wwiser::Object& container) {
    std::vector<PlaylistWeight> weights;
    if (container.name() != "CAkRanSeqCntr") {
        return weights;
    }
    for (const NodeView& item : initial_values(container).object("CAkPlayList").list("pItems").items()) {
        const wwiser::Field* scaled = item.field("weight");
        const wwiser::Field* field = scaled ? scaled : item.field("ucWeight");
        if (!field) {
            continue;
        }
        const double stored = field_number(*field).value_or(0);
        weights.push_back({item.integer_or("ulPlayID", 0), field, scaled ? stored / kWeightScale : stored});
    }
    return weights;
}

wwiser::FieldValue weight_value(const wwiser::Field& field, double weight) {
    const bool scaled = field.name() == "weight";
    const double stored = std::round(scaled ? weight * kWeightScale : weight);
    if (stored < 1 || weight > kMaxWeight) {
        throw wwiser::Error(scaled ? "the weight goes from 0.001 to 100" : "the weight goes from 1 to 100");
    }
    if (std::holds_alternative<std::uint64_t>(field.value())) {
        return static_cast<std::uint64_t>(stored);
    }
    return static_cast<std::int64_t>(stored);
}

std::optional<FieldEdit> weight_flag_edit(const wwiser::Object& container) {
    const auto weights = playlist_weights(container);
    if (weights.empty()) {
        return std::nullopt;
    }
    const bool differ = std::ranges::any_of(weights, [&](const PlaylistWeight& item) {
        return item.weight != weights.front().weight;
    });
    const NodeView initial = initial_values(container);
    const wwiser::Field* own = initial.field("_bIsUsingWeight");  // a field of its own up to v89
    const wwiser::Field* bits = own ? own : initial.field("byBitVector");
    if (!bits) {
        return std::nullopt;
    }
    const std::int64_t current = bits->int_value();
    const std::int64_t wanted = own ? std::int64_t{differ} : (current & ~std::int64_t{1}) | std::int64_t{differ};
    if (wanted == current) {
        return std::nullopt;
    }
    if (std::holds_alternative<std::uint64_t>(bits->value())) {
        return FieldEdit{bits, static_cast<std::uint64_t>(wanted)};
    }
    return FieldEdit{bits, wanted};
}

std::unordered_set<std::int64_t> used_ids(std::span<const wwiser::Root* const> banks) {
    std::unordered_set<std::int64_t> ids;
    for (const auto* bank : banks) {
        for (const auto* object : hirc_items(*bank)) {
            if (const auto id = wwiser::Hierarchy::id(*object)) {
                ids.insert(*id);
            }
            for (const auto media : source_ids(*object)) {
                ids.insert(media);
            }
        }
        for (const auto& entry : bank_media_entries(*bank)) {
            ids.insert(entry.id);
        }
    }
    return ids;
}

std::int64_t free_id(const std::unordered_set<std::int64_t>& used, std::string_view seed) {
    std::string text(seed);
    for (int attempt = 1;; ++attempt) {
        const std::int64_t id = wwiser::fnv::hash(text) & kIdMask;
        if (id != 0 && !used.contains(id)) {
            return id;
        }
        text = std::format("{}#{}", seed, attempt);
    }
}

std::unique_ptr<wwiser::Root> with_variant(const wwiser::Root& bank, const NewVariant& variant) {
    auto work = wwiser::rebuild(bank);
    wwiser::Object& container = find_container(*work, variant.container);
    const auto kind = *container_kind(container);
    wwiser::Object& like = find_object(*work, variant.like, "CAkSound");
    if (!plays_wem(like)) {
        throw wwiser::Error(std::format("{} plays no .wem", variant.like));
    }
    wwiser::insert_hirc_object(*work, wwiser::copy_hirc_object(like, variant.sound), &container);
    wwiser::add_child(container, variant.sound);
    if (kind == ContainerKind::Random) {
        add_playlist_item(container, variant.like, variant.sound);
    } else if (kind == ContainerKind::Switch) {
        add_switch_params(container, variant.like, variant.sound);
        if (variant.switch_id) {
            add_switch_node(container, *variant.switch_id, variant.sound);
        }
    }
    if (const auto part = bank_part(variant); !part.empty()) {
        wwiser::add_media(*work, variant.media, part);
    }

    auto result = wwiser::rebuild(*work);
    check_parsed(bank, *result);
    wwiser::Object& copy = find_object(*result, variant.sound, "CAkSound");
    set_field(copy, "DirectParentID", variant.container);  // `like` may be deeper
    play_new_media(copy, variant);
    return result;
}

std::vector<std::int64_t> subtree(const wwiser::Root& bank, std::int64_t id) {
    const auto objects = objects_by_id(bank);
    std::vector<std::int64_t> ids{id};
    for (std::size_t i = 0; i < ids.size(); ++i) {  // grows while walked
        const auto it = objects.find(ids[i]);
        if (it == objects.end()) {
            continue;
        }
        for (const auto child : child_ids(*it->second)) {
            if (std::ranges::find(ids, child) == ids.end()) {
                ids.push_back(child);
            }
        }
    }
    return ids;
}

RemovedVariant without_variant(const wwiser::Root& bank, std::int64_t container_id, std::int64_t sound_id,
                               bool drop_references) {
    auto work = wwiser::rebuild(bank);
    wwiser::Object& container = find_container(*work, container_id);
    check_child(container, sound_id);
    if (child_ids(container).size() < 2) {
        throw wwiser::Error(std::format("{} is the last sound of {}", sound_id, container_id));
    }
    const auto removed = subtree(*work, sound_id);
    std::vector<std::int64_t> media;
    for (const auto id : removed) {
        if (const auto* object = wwiser::find_hirc_object(*work, id)) {
            const auto ids = source_ids(*object);
            media.insert(media.end(), ids.begin(), ids.end());
        }
    }

    wq::drop_references(*work, sound_id, [container_id](std::int64_t object) { return object == container_id; });
    RemovedVariant result;
    if (drop_references) {
        const auto outside = [&removed](std::int64_t object) {
            return std::ranges::find(removed, object) == removed.end();
        };
        for (const auto id : removed) {
            const auto dropped = wq::drop_references(*work, id, outside);
            result.references.insert(result.references.end(), dropped.begin(), dropped.end());
        }
    }
    for (const auto id : removed) {
        wwiser::remove_hirc_object(*work, id);
    }
    for (const auto id : media) {
        if (!played_in(*work, id)) {
            wwiser::remove_media(*work, id);  // false if it was streamed
        }
    }

    result.bank = wwiser::rebuild(*work);
    check_parsed(bank, *result.bank);
    if (container_kind(container) == ContainerKind::Random) {
        fit_avoid_repeat(find_object(*result.bank, container_id, "CAkRanSeqCntr"));
    }
    return result;
}

}  // namespace wq
