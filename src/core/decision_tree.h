#pragma once

#include "core/bank_view.h"

#include <cstdint>
#include <random>
#include <span>
#include <vector>

// The decision tree of a music switch container or a dialogue event
// (AkDecisionTree): each level matches the value of one game sync group,
// the leaves name the object that plays. Read for the project export, and
// later for playback.

namespace wq {

// A state or switch group the tree decides on, in level order.
struct DecisionArgument {
    std::int64_t group_id = 0;
    bool state = false;  // AkGroupType: 0 switch, 1 state
};

struct DecisionNode {
    std::int64_t key = 0;            // switch or state id; 0: any value (and the root)
    std::int64_t audio_node_id = 0;  // leaves only
    std::int64_t weight = 50;
    std::int64_t probability = 100;
    std::vector<DecisionNode> children;
    // The fields of a leaf in the bank, edited in place.
    const wwiser::Field* audio_node_field = nullptr;
    const wwiser::Field* weight_field = nullptr;
    const wwiser::Field* probability_field = nullptr;
};

struct DecisionTree {
    std::vector<DecisionArgument> arguments;
    std::int64_t mode = 0;  // AkDecisionTree::Mode: 0 best match, 1 weighted
    DecisionNode root;
};

// One leaf with the values on the way to it: a key per argument.
struct DecisionPath {
    std::vector<std::int64_t> keys;
    std::int64_t audio_node_id = 0;
    std::int64_t weight = 50;
    std::int64_t probability = 100;
    const DecisionNode* leaf = nullptr;  // in the tree the paths are of
};

// `owner` holds "Arguments", "uMode" and "AkDecisionTree"
// (MusicSwitchCntrInitialValues, DialogueEventInitialValues).
DecisionTree read_decision_tree(const NodeView& owner);

// The leaves at the depth of the arguments, in tree order.
std::vector<DecisionPath> decision_paths(const DecisionTree& tree);

// The object the tree plays for the values of its arguments (0 for a group
// without a value); 0 for nothing. Best match takes the value's own key at
// each level, else the "any" key (0), and goes back up from a branch without
// a leaf. Weighted mode chooses among all the matching leaves by weight,
// then plays it by its probability.
std::int64_t decision_leaf(const DecisionTree& tree, std::span<const std::int64_t> values, std::mt19937& random);

}  // namespace wq
