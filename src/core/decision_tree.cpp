#include "core/decision_tree.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace wq {
namespace {

constexpr int kMaxDepth = 64;  // a broken bank must not recurse forever

DecisionNode read_node(const NodeView& item, int depth) {
    DecisionNode node;
    node.key = item.integer_or("key", 0);
    node.audio_node_id = item.integer_or("audioNodeId", 0);
    node.weight = item.integer_or("uWeight", 50);
    node.probability = item.integer_or("uProbability", 100);
    node.audio_node_field = item.field("audioNodeId");
    node.weight_field = item.field("uWeight");
    node.probability_field = item.field("uProbability");
    if (depth < kMaxDepth) {
        for (const NodeView& child : item.list("pNodes").items()) {
            node.children.push_back(read_node(child, depth + 1));
        }
    }
    return node;
}

void collect_paths(const DecisionNode& node, std::size_t depth, std::vector<std::int64_t>& keys,
                   std::vector<DecisionPath>& out) {
    if (keys.size() == depth) {
        if (node.children.empty()) {
            out.push_back({keys, node.audio_node_id, node.weight, node.probability, &node});
        }
        return;
    }
    for (const DecisionNode& child : node.children) {
        keys.push_back(child.key);
        collect_paths(child, depth, keys, out);
        keys.pop_back();
    }
}

// Best match below `node` at `level`: the value's own key first, then "any".
const DecisionNode* best_match(const DecisionNode& node, std::size_t level, std::span<const std::int64_t> values) {
    if (level == values.size()) {
        return node.children.empty() ? &node : nullptr;
    }
    for (const std::int64_t key : {values[level], std::int64_t{0}}) {
        for (const DecisionNode& child : node.children) {
            if (child.key != key) {
                continue;
            }
            if (const DecisionNode* leaf = best_match(child, level + 1, values)) {
                return leaf;
            }
        }
        if (values[level] == 0) {
            break;  // "any" was the value itself
        }
    }
    return nullptr;
}

std::int64_t weighted_leaf(const DecisionTree& tree, std::span<const std::int64_t> values, std::mt19937& random) {
    std::vector<DecisionPath> matching;
    for (DecisionPath& path : decision_paths(tree)) {
        bool match = true;
        for (std::size_t level = 0; level < path.keys.size() && match; ++level) {
            match = path.keys[level] == 0 || path.keys[level] == values[level];
        }
        if (match) {
            matching.push_back(std::move(path));
        }
    }
    if (matching.empty()) {
        return 0;
    }
    std::vector<double> weights;
    for (const DecisionPath& path : matching) {
        weights.push_back(static_cast<double>(std::max<std::int64_t>(path.weight, 0)));
    }
    const bool any_weight = std::ranges::any_of(weights, [](double weight) { return weight > 0; });
    std::size_t index = 0;
    if (any_weight) {
        index = std::discrete_distribution<std::size_t>(weights.begin(), weights.end())(random);
    }
    const DecisionPath& chosen = matching[index];
    const double roll = std::uniform_real_distribution<double>(0, 100)(random);
    return roll < static_cast<double>(chosen.probability) ? chosen.audio_node_id : 0;
}

}  // namespace

std::int64_t decision_leaf(const DecisionTree& tree, std::span<const std::int64_t> values, std::mt19937& random) {
    if (values.size() != tree.arguments.size()) {
        return 0;
    }
    if (tree.mode == 1) {
        return weighted_leaf(tree, values, random);
    }
    const DecisionNode* leaf = best_match(tree.root, 0, values);
    return leaf ? leaf->audio_node_id : 0;
}

DecisionTree read_decision_tree(const NodeView& owner) {
    DecisionTree tree;
    for (const NodeView& item : owner.object("Arguments").list("pArguments").items()) {
        tree.arguments.push_back({item.integer_or("ulGroup", 0), item.integer_or("eGroupType", 0) == 1});
    }
    tree.mode = owner.integer_or("uMode", 0);
    const std::vector<NodeView> roots = owner.object("AkDecisionTree").list("pNodes").items();
    if (!roots.empty()) {
        tree.root = read_node(roots.front(), 0);
    }
    return tree;
}

std::vector<DecisionPath> decision_paths(const DecisionTree& tree) {
    std::vector<DecisionPath> out;
    std::vector<std::int64_t> keys;
    collect_paths(tree.root, tree.arguments.size(), keys, out);
    return out;
}

}  // namespace wq
