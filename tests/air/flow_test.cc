// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "flow.h"

#include <gtest/gtest.h>

#include <random>
#include <string>

namespace nightcap::air {
namespace {

constexpr std::size_t kStepLimit = 300;

std::vector<int> WalkGraph(const FlowGraph& graph, const std::vector<bool>& decisions) {
    std::vector<int> trace;
    std::size_t decision = 0;
    for (int node = 0; trace.size() < kStepLimit;) {
        trace.push_back(node);
        const std::vector<int>& successors = graph.successors[static_cast<std::size_t>(node)];
        if (successors.empty()) break;
        node = successors.size() == 1 ? successors[0] : successors[decisions[decision++ % decisions.size()] ? 0 : 1];
    }
    return trace;
}

// Runs a Flow tree the way SPIR-V would, and fails on what SPIR-V forbids:
// a break or continue of anything but the innermost loop.
class FlowWalk {
public:
    FlowWalk(const FlowGraph& graph, const std::vector<bool>& decisions) : graph_(graph), decisions_(decisions) {}

    std::vector<int> Run(const std::vector<Flow>& code) {
        const Signal signal = Sequence(code);
        EXPECT_TRUE(signal == Signal::kNormal || signal == Signal::kReturn || signal == Signal::kLimit);
        EXPECT_TRUE(scopes_.empty());
        return trace_;
    }

private:
    enum class Signal { kNormal, kBreak, kContinue, kReturn, kLimit };

    Signal Sequence(const std::vector<Flow>& code) {
        for (const Flow& flow : code) {
            const Signal signal = One(flow);
            if (signal != Signal::kNormal) return signal;
        }
        return Signal::kNormal;
    }

    Signal One(const Flow& flow) {
        switch (flow.kind) {
        case Flow::Kind::kNode:
            if (trace_.size() >= kStepLimit) return Signal::kLimit;
            trace_.push_back(flow.id);
            return graph_.successors[static_cast<std::size_t>(flow.id)].empty() ? Signal::kReturn : Signal::kNormal;
        case Flow::Kind::kIf: return Sequence(decisions_[decision_++ % decisions_.size()] ? flow.body : flow.otherwise);
        case Flow::Kind::kLoop:
        case Flow::Kind::kOnce:
            for (;;) {
                scopes_.push_back(&flow);
                const Signal signal = Sequence(flow.body);
                scopes_.pop_back();
                if (signal == Signal::kContinue) continue;
                return signal == Signal::kBreak ? Signal::kNormal : signal;
            }
        case Flow::Kind::kBreak:
            EXPECT_FALSE(scopes_.empty());
            if (!scopes_.empty()) {
                EXPECT_EQ(scopes_.back()->id, flow.id);
            }
            return Signal::kBreak;
        case Flow::Kind::kContinue:
            EXPECT_FALSE(scopes_.empty());
            if (!scopes_.empty()) {
                EXPECT_EQ(scopes_.back()->id, flow.id);
                EXPECT_EQ(scopes_.back()->kind, Flow::Kind::kLoop);
            }
            return Signal::kContinue;
        case Flow::Kind::kSetRoute:
            EXPECT_NE(flow.id, 0);
            route_ = flow.id;
            return Signal::kNormal;
        case Flow::Kind::kIfRoute:
            if (route_ != flow.id) return Signal::kNormal;
            route_ = 0;
            return Sequence(flow.body);
        }
        return Signal::kNormal;
    }

    const FlowGraph& graph_;
    const std::vector<bool>& decisions_;
    std::vector<const Flow*> scopes_;
    std::vector<int> trace_;
    std::size_t decision_ = 0;
    int route_ = 0;
};

int Count(const std::vector<Flow>& code, Flow::Kind kind) {
    int count = 0;
    for (const Flow& flow : code) {
        count += (flow.kind == kind ? 1 : 0) + Count(flow.body, kind) + Count(flow.otherwise, kind);
    }
    return count;
}

// The tree must run the same nodes as the graph, whatever its branches do.
void ExpectSameWalks(const FlowGraph& graph, const std::vector<Flow>& code, std::uint32_t seed) {
    std::mt19937 random(seed);
    for (int round = 0; round < 40; ++round) {
        std::vector<bool> decisions(37);
        for (std::size_t i = 0; i < decisions.size(); ++i) decisions[i] = (random() & 1u) != 0;
        ASSERT_EQ(FlowWalk(graph, decisions).Run(code), WalkGraph(graph, decisions)) << "seed " << seed;
    }
}

std::vector<Flow> Structured(const FlowGraph& graph) {
    const auto code = Structure(graph);
    EXPECT_TRUE(code) << code.error().message;
    if (!code) return {};
    ExpectSameWalks(graph, *code, 1);
    return *code;
}

TEST(Flow, StraightLineAndDiamondNeedNoLoop) {
    const auto line = Structured({{{1}, {2}, {}}});
    EXPECT_EQ(line.size(), 3u);
    // 0 ? 1 : 2, both to 3.
    const auto diamond = Structured({{{1, 2}, {3}, {3}, {}}});
    EXPECT_EQ(Count(diamond, Flow::Kind::kIf), 1);
    EXPECT_EQ(Count(diamond, Flow::Kind::kOnce) + Count(diamond, Flow::Kind::kLoop), 0);
    EXPECT_EQ(Count(diamond, Flow::Kind::kBreak), 0);
}

TEST(Flow, ALoopBreaksWithoutARoute) {
    // while (0) { 1 } 2, and do { 0 } while (0); 1.
    const auto head_tested = Structured({{{1, 2}, {0}, {}}});
    EXPECT_EQ(Count(head_tested, Flow::Kind::kLoop), 1);
    EXPECT_EQ(Count(head_tested, Flow::Kind::kContinue), 1);
    EXPECT_EQ(Count(head_tested, Flow::Kind::kSetRoute), 0);
    EXPECT_EQ(Count(head_tested, Flow::Kind::kOnce), 0);
    const auto tail_tested = Structured({{{0, 1}, {}}});
    EXPECT_EQ(Count(tail_tested, Flow::Kind::kLoop), 1);
    EXPECT_EQ(Count(tail_tested, Flow::Kind::kSetRoute), 0);
}

TEST(Flow, AnEarlyExitFromNestedBranchesUsesAOnceBlock) {
    // 0 ? (1 ? 4 : 2) : 3; 2 and 3 go to 4 through 5, so 1's jump to 4 skips code.
    const auto code = Structured({{{1, 3}, {4, 2}, {5}, {5}, {}, {4}}});
    EXPECT_EQ(Count(code, Flow::Kind::kOnce), 1);
    EXPECT_EQ(Count(code, Flow::Kind::kSetRoute), 0);
}

TEST(Flow, LeavingTwoLoopsAtOnceTakesARoute) {
    // Outer loop 0, inner loop 1; 2 leaves both for 4; 3 continues the outer.
    const auto code = Structured({{{1}, {2, 3}, {4, 1}, {0, 5}, {}, {}}});
    EXPECT_EQ(Count(code, Flow::Kind::kLoop), 2);
    EXPECT_GE(Count(code, Flow::Kind::kSetRoute), 1);
    EXPECT_GE(Count(code, Flow::Kind::kIfRoute), 1);
}

TEST(Flow, RejectsGraphsItCannotStructure) {
    EXPECT_FALSE(Structure({}));
    EXPECT_FALSE(Structure({{{1, 2, 0}, {}, {}}}));
    EXPECT_FALSE(Structure({{{7}}}));
    EXPECT_FALSE(Structure({{{-1}}}));
    // A loop of 1 and 2 entered at both.
    const auto irreducible = Structure({{{1, 2}, {2}, {1, 3}, {}}});
    ASSERT_FALSE(irreducible);
    EXPECT_NE(irreducible.error().message.find("more than one block"), std::string::npos);
}

TEST(Flow, UnreachableBlocksAreLeftOut) {
    const auto code = Structured({{{2}, {2}, {}}});
    EXPECT_EQ(Count(code, Flow::Kind::kNode), 2);
}

TEST(Flow, RandomGraphsRunTheSameNodes) {
    std::mt19937 random(20261112);
    int structured = 0;
    for (std::uint32_t seed = 0; seed < 4000; ++seed) {
        const std::size_t size = 2 + random() % 11;
        FlowGraph graph;
        graph.successors.resize(size);
        for (std::size_t node = 0; node < size; ++node) {
            const std::uint32_t ways = random() % 8;
            const std::size_t count = ways == 0 ? 0 : ways < 4 ? 1 : 2;
            for (std::size_t i = 0; i < count; ++i) {
                // Mostly forward, so that many graphs are reducible.
                const bool forward = random() % 4 != 0 && node + 1 < size;
                const std::size_t target = forward ? node + 1 + random() % (size - node - 1) : random() % size;
                graph.successors[node].push_back(static_cast<int>(target));
            }
        }
        const auto code = Structure(graph);
        if (!code) continue;
        ++structured;
        ExpectSameWalks(graph, *code, seed);
        if (::testing::Test::HasFailure()) return;
    }
    EXPECT_GT(structured, 1500);
}

}
}
