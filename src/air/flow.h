// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef NIGHTCAP_SRC_AIR_FLOW_H_
#define NIGHTCAP_SRC_AIR_FLOW_H_

#include <vector>

#include "nightcap/base/result.h"

namespace nightcap::air {

struct FlowGraph {
    // No successor returns, one jumps, two branch on the node's condition:
    // the first when it is true.
    std::vector<std::vector<int>> successors;
};

// SPIR-V only allows nested loops and selections, left by a branch to the
// innermost loop's end or its continue point. This is a FlowGraph in that
// form.
struct Flow {
    enum class Kind {
        kNode,
        kIf,  // branch on node `id`'s condition: `body` when true, else `otherwise`
        kLoop,
        kOnce,  // `body` once, as a loop so that kBreak can leave it early
        kBreak,
        kContinue,
        kSetRoute,
        kIfRoute,  // when a kSetRoute before a kBreak left exit `id`: forget it, run `body`
    };
    Kind kind = Kind::kNode;
    int id = 0;
    std::vector<Flow> body;
    std::vector<Flow> otherwise;
};

// Fails for a graph that is not reducible: one with a loop entered at more
// than one node.
Result<std::vector<Flow>> Structure(const FlowGraph& graph);

}

#endif
