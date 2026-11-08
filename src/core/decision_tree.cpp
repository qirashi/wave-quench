#include "core/decision_tree.hpp"

#include <cstddef>

namespace wwtools {
namespace {

constexpr int kMaxDepth = 64;  // a broken bank must not recurse forever

DecisionNode read_node(const NodeView& item, int depth) {
    DecisionNode node;
    node.key = item.integer_or("key", 0);
    node.audio_node_id = item.integer_or("audioNodeId", 0);
    node.weight = item.integer_or("uWeight", 50);
    node.probability = item.integer_or("uProbability", 100);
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
            out.push_back({keys, node.audio_node_id, node.weight, node.probability});
        }
        return;
    }
    for (const DecisionNode& child : node.children) {
        keys.push_back(child.key);
        collect_paths(child, depth, keys, out);
        keys.pop_back();
    }
}

}  // namespace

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

}  // namespace wwtools
