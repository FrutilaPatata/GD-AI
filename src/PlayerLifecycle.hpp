#pragma once
#include <cstddef>
namespace gdai {
inline bool playerOwnerMatches(void const* expected, void const* current, void const* playerOwner) {
    return expected && current == expected && playerOwner == expected;
}
// Snapshot children before removing actions: an action can own a child's last
// parent reference. Snapshot handles keep nodes alive through recursive cleanup.
template<class Node, class Snapshot> size_t cancelActionTree(Node* node, Snapshot const& childrenOf) {
    if (!node) return 0;
    auto children = childrenOf(node);
    node->stopAllActions();
    size_t count = 1;
    for (auto const& child : children) count += cancelActionTree(child.data(), childrenOf);
    return count;
}
}
