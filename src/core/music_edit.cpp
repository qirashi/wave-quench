#include "core/music_edit.h"

#include "core/bank_view.h"
#include "core/edit_tools.h"
#include "core/music.h"
#include "core/states.h"
#include "core/variants.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <format>
#include <set>
#include <string>
#include <unordered_map>

namespace wq {
namespace {

wwiser::Object& find_music(wwiser::Root& bank, std::int64_t id, std::string_view kind = {}) {
    wwiser::Object* object = wwiser::find_hirc_object(bank, id);
    if (!object || !object->name().starts_with("CAkMusic") || (!kind.empty() && object->name() != kind)) {
        throw wwiser::Error(std::format("{} has no {} {}", bank.filename(), kind.empty() ? "music object" : kind, id));
    }
    return *object;
}

// The rules of a music container and the rule `index`.
std::pair<wwiser::List*, wwiser::Object*> rule_at(wwiser::Object& container, std::size_t index) {
    wwiser::Object* params = wwiser::find_object(container, "MusicTransNodeParams");
    wwiser::List* rules = params ? find_list(*params, "pRules") : nullptr;
    const auto items = rules ? list_items(*rules) : std::vector<wwiser::Object*>{};
    if (index >= items.size()) {
        throw wwiser::Error(std::format("{} has no transition rule {}", *wwiser::Hierarchy::id(container), index));
    }
    return {rules, items[index]};
}

std::unique_ptr<wwiser::Root> parsed(const wwiser::Root& bank, const wwiser::Root& work) {
    auto result = wwiser::rebuild(work);
    check_parsed(bank, *result);
    return result;
}

// Keys compared as the game stores them: unsigned 32 bits.
std::uint32_t key_order(std::int64_t key) noexcept {
    return static_cast<std::uint32_t>(key);
}

void sort_tree(DecisionNode& node) {
    std::ranges::sort(node.children, {}, [](const DecisionNode& child) { return key_order(child.key); });
    for (DecisionNode& child : node.children) {
        sort_tree(child);
    }
}

// The child with `key`, added (sorted in later) when `add`.
DecisionNode* child_with_key(DecisionNode& node, std::int64_t key, bool add) {
    const auto found = std::ranges::find(node.children, key, &DecisionNode::key);
    if (found != node.children.end()) {
        return &*found;
    }
    if (!add) {
        return nullptr;
    }
    DecisionNode& child = node.children.emplace_back();
    child.key = key;
    return &child;
}

void check_keys(const DecisionTree& tree, std::span<const std::int64_t> keys) {
    if (keys.size() != tree.arguments.size() || keys.empty()) {
        throw wwiser::Error(
            std::format("a path of this tree has {} values, not {}", tree.arguments.size(), keys.size()));
    }
}

// The leaf at `keys`, or nullptr.
const DecisionNode* leaf_at(const DecisionNode& root, std::span<const std::int64_t> keys) {
    const DecisionNode* node = &root;
    for (const auto key : keys) {
        const auto found = std::ranges::find(node->children, key, &DecisionNode::key);
        if (found == node->children.end()) {
            return nullptr;
        }
        node = &*found;
    }
    return node->children.empty() ? node : nullptr;
}

// Removes the leaf at keys[level..] below `node`; true if `node` is left empty.
bool remove_leaf(DecisionNode& node, std::span<const std::int64_t> keys) {
    if (keys.empty()) {
        return true;
    }
    const auto found = std::ranges::find(node.children, keys.front(), &DecisionNode::key);
    if (found == node.children.end()) {
        return false;
    }
    if (remove_leaf(*found, keys.subspan(1))) {
        node.children.erase(found);
    }
    return node.children.empty();
}

void clear_fields(DecisionNode& node) {
    node.audio_node_field = nullptr;
    node.weight_field = nullptr;
    node.probability_field = nullptr;
    for (DecisionNode& child : node.children) {
        clear_fields(child);
    }
}

// The order the bank keeps the nodes in: siblings together, then the
// children of each sibling, depth first (the parser reads them so).
void lay_out(const std::vector<const DecisionNode*>& group, std::vector<const DecisionNode*>& order,
             std::unordered_map<const DecisionNode*, std::size_t>& first_child) {
    order.insert(order.end(), group.begin(), group.end());
    for (const DecisionNode* node : group) {
        if (node->children.empty()) {
            continue;
        }
        first_child[node] = order.size();
        std::vector<const DecisionNode*> children;
        for (const DecisionNode& child : node->children) {
            children.push_back(&child);
        }
        lay_out(children, order, first_child);
    }
}

void append(std::vector<std::uint8_t>& bytes, const std::vector<std::uint8_t>& more) {
    bytes.insert(bytes.end(), more.begin(), more.end());
}

// Tracks of the tree's version have weight and probability (read_tree_weights).
bool has_weights(std::uint32_t version) {
    return (version > 29 && version <= 36) || version > 45;
}

void add_value(std::set<std::int64_t>& values, std::int64_t value) {
    if (value != 0) {
        values.insert(value);
    }
}

void add_tree_keys(const DecisionNode& node, std::size_t level, const std::vector<DecisionArgument>& arguments,
                   std::int64_t group, std::set<std::int64_t>& values) {
    for (const DecisionNode& child : node.children) {
        if (level < arguments.size() && arguments[level].group_id == group) {
            add_value(values, child.key);
        }
        add_tree_keys(child, level + 1, arguments, group, values);
    }
}

}  // namespace

std::unique_ptr<wwiser::Root> with_rule_copied(const wwiser::Root& bank, std::int64_t container, std::size_t index) {
    auto work = wwiser::rebuild(bank);
    auto [rules, rule] = rule_at(find_music(*work, container), index);
    wwiser::insert_item(*rules, list_items(*rules).size(), wwiser::node_bytes(*rule));
    return parsed(bank, *work);
}

std::unique_ptr<wwiser::Root> without_rule(const wwiser::Root& bank, std::int64_t container, std::size_t index) {
    auto work = wwiser::rebuild(bank);
    auto [rules, rule] = rule_at(find_music(*work, container), index);
    if (list_items(*rules).size() <= 1) {
        throw wwiser::Error(std::format("{} keeps at least one transition rule", container));
    }
    wwiser::remove_item(*rule);
    return parsed(bank, *work);
}

std::unique_ptr<wwiser::Root> with_decision_tree(const wwiser::Root& bank, std::int64_t container,
                                                 const DecisionTree& tree) {
    auto work = wwiser::rebuild(bank);
    wwiser::Object& music = find_music(*work, container, "CAkMusicSwitchCntr");
    wwiser::Object* nodes = wwiser::find_object(music, "AkDecisionTree");
    wwiser::Field* size = wwiser::find_field(music, "uTreeDataSize");
    wwiser::List* top = nodes ? find_list(*nodes, "pNodes") : nullptr;
    const auto roots = top ? list_items(*top) : std::vector<wwiser::Object*>{};
    const wwiser::Field* first = roots.empty() ? nullptr : wwiser::find_field(*roots.front(), "key");
    if (!size || !first || !first->offset()) {
        throw wwiser::Error(std::format("{} has no decision tree", container));
    }
    DecisionNode root = tree.root;
    sort_tree(root);
    auto bytes = encode_decision_tree(*work, root, has_weights(work->version()));
    const auto start = *first->offset();
    size->set_value(static_cast<std::int64_t>(bytes.size()));
    work->remove_node(*roots.front());
    work->insert_bytes(start, *nodes, std::move(bytes), "AkDecisionTree");
    return parsed(bank, *work);
}

DecisionTree tree_with_path(DecisionTree tree, std::span<const std::int64_t> keys, std::int64_t audio_node) {
    check_keys(tree, keys);
    if (leaf_at(tree.root, keys)) {
        throw wwiser::Error("the tree has a path with these values");
    }
    clear_fields(tree.root);
    DecisionNode* node = &tree.root;
    for (std::size_t level = 0; level < keys.size(); ++level) {
        node = child_with_key(*node, keys[level], true);
        if (level + 1 < keys.size() && node->children.empty() && node->audio_node_id != 0) {
            throw wwiser::Error("a leaf of the tree is in the way of the path");
        }
    }
    node->audio_node_id = audio_node;
    sort_tree(tree.root);
    return tree;
}

DecisionTree tree_without_path(DecisionTree tree, std::span<const std::int64_t> keys) {
    check_keys(tree, keys);
    if (!leaf_at(tree.root, keys)) {
        throw wwiser::Error("the tree has no path with these values");
    }
    clear_fields(tree.root);
    remove_leaf(tree.root, keys);
    return tree;
}

DecisionTree tree_with_path_moved(DecisionTree tree, std::span<const std::int64_t> from,
                                  std::span<const std::int64_t> to) {
    check_keys(tree, from);
    const DecisionNode* leaf = leaf_at(tree.root, from);
    if (!leaf) {
        throw wwiser::Error("the tree has no path with these values");
    }
    const DecisionNode moved = *leaf;
    tree = tree_with_path(tree_without_path(std::move(tree), from), to, moved.audio_node_id);
    DecisionNode* node = &tree.root;
    for (const auto key : to) {
        node = child_with_key(*node, key, false);
    }
    node->weight = moved.weight;
    node->probability = moved.probability;
    return tree;
}

std::vector<std::uint8_t> encode_decision_tree(const wwiser::Root& bank, const DecisionNode& root, bool weights) {
    std::vector<const DecisionNode*> order;
    std::unordered_map<const DecisionNode*, std::size_t> first_child;
    lay_out({&root}, order, first_child);
    std::vector<std::uint8_t> bytes;
    const auto u32 = [&bank](std::int64_t value) {
        return wwiser::encode_field(bank, wwiser::FieldType::U32, std::int64_t{key_order(value)});
    };
    for (const DecisionNode* node : order) {
        append(bytes, u32(node->key));
        if (node->children.empty()) {
            append(bytes, u32(node->audio_node_id));
        } else {
            if (first_child.at(node) > 0xFFFF || node->children.size() > 0xFFFF) {
                throw wwiser::Error("the decision tree has too many nodes");
            }
            append(bytes, wwiser::encode_field(bank, wwiser::FieldType::U16, std::int64_t(first_child.at(node))));
            append(bytes, wwiser::encode_field(bank, wwiser::FieldType::U16, std::int64_t(node->children.size())));
        }
        if (weights) {
            append(bytes, wwiser::encode_field(bank, wwiser::FieldType::U16, node->weight));
            append(bytes, wwiser::encode_field(bank, wwiser::FieldType::U16, node->probability));
        }
    }
    return bytes;
}

std::vector<std::int64_t> known_group_values(const wwiser::Hierarchy& hierarchy, std::int64_t group) {
    std::set<std::int64_t> values;
    for (const wwiser::Object* object : hierarchy.objects()) {
        const auto kind = object->name();
        const NodeView initial = initial_values(*object);
        if (kind == "CAkSwitchCntr" && initial.integer_or("ulGroupID", 0) == group) {
            for (const SwitchGroup& value : switch_groups(*object)) {
                add_value(values, value.id);
            }
        } else if (kind == "CAkMusicSwitchCntr") {
            const DecisionTree tree = read_decision_tree(initial);
            add_tree_keys(tree.root, 0, tree.arguments, group, values);
        } else if (kind == "CAkMusicTrack") {
            const auto track = read_music_track(initial);
            if (track.switching && track.switching->group_id == group) {
                for (const auto value : track.switching->values) {
                    add_value(values, value);
                }
            }
        }
        if (const NodeView chunk = node_base(*object).object("StateChunk")) {
            for (const StateGroupUse& use : read_state_chunk(chunk).groups) {
                if (use.group_id == group) {
                    for (const StateAssignment& state : use.states) {
                        add_value(values, state.state_id);
                    }
                }
            }
        }
    }
    return {values.begin(), values.end()};
}

}  // namespace wq
