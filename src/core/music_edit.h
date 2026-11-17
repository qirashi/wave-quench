#pragma once

#include "core/decision_tree.h"

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

// Structure edits of interactive music: transition rules copied and
// removed, paths of a decision tree added, moved and removed. As in
// variants.h, an edit gives the bank parsed again with it, and throws
// wwiser::Error if the result doesn't parse as cleanly as the bank.
//
// The tree is written anew whole, as the bank stores it: a flat array of
// nodes, each level's siblings together and sorted by key (the game looks a
// value up by binary search), a sibling's children after them, depth first.

namespace wq {

// The rule `index` of a music container copied to the end of its rules.
// The last rule is checked first, so the copy wins until it is edited.
std::unique_ptr<wwiser::Root> with_rule_copied(const wwiser::Root& bank, std::int64_t container, std::size_t index);
// The rule `index` removed. A container keeps at least one rule.
std::unique_ptr<wwiser::Root> without_rule(const wwiser::Root& bank, std::int64_t container, std::size_t index);

// The music switch with the nodes of `tree` (its arguments and mode stay).
std::unique_ptr<wwiser::Root> with_decision_tree(const wwiser::Root& bank, std::int64_t container,
                                                 const DecisionTree& tree);

// A new leaf playing `audio_node` (weight 50, probability 100) at `keys`,
// one per argument (0: any value). Throws wwiser::Error if the tree has a
// leaf there or `keys` doesn't fit the arguments.
DecisionTree tree_with_path(DecisionTree tree, std::span<const std::int64_t> keys, std::int64_t audio_node);
// The leaf at `keys` removed with the branches left empty. Throws if there is none.
DecisionTree tree_without_path(DecisionTree tree, std::span<const std::int64_t> keys);
// The leaf at `from` taken to `to`, with what it plays, its weight and probability.
DecisionTree tree_with_path_moved(DecisionTree tree, std::span<const std::int64_t> from,
                                  std::span<const std::int64_t> to);

// The node array of the tree as the bank stores it (AkDecisionTree::Node:
// key, then the audio node or the index and count of the children, then
// weight and probability if `weights`).
std::vector<std::uint8_t> encode_decision_tree(const wwiser::Root& bank, const DecisionNode& root, bool weights);

// The values of a switch or state group the open banks know: of Switch
// containers, decision trees, switch tracks and state settings.
std::vector<std::int64_t> known_group_values(const wwiser::Hierarchy& hierarchy, std::int64_t group);

}  // namespace wq
