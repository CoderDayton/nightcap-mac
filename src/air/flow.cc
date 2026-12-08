// Copyright 2026 CoderDayton
// SPDX-License-Identifier: GPL-3.0-or-later

#include "flow.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace nightcap::air {
namespace {

// The dominator-tree translation of Ramsey, "Beyond Relooper" (ICFP 2022):
// a loop for each loop header, and for each node that several forward
// branches reach, a block that ends where that node starts.
struct Raw {
    enum class Kind { kNode, kIf, kLoop, kBlock, kJump };
    Kind kind = Kind::kNode;
    // The node; for kBlock the node that follows it; for kJump a label.
    int id = 0;
    std::vector<Raw> body;
    std::vector<Raw> otherwise;
};

// Labels: leaving the block that node `n` follows, or continuing loop `n`.
constexpr int ExitOf(int node) { return node * 2; }
constexpr int ContinueOf(int node) { return node * 2 + 1; }
constexpr bool IsExit(int label) { return label % 2 == 0; }
// What kSetRoute stores: never 0, which means no exit is remembered.
constexpr int RouteOf(int label) { return label + 1; }

class Tree {
public:
    explicit Tree(const FlowGraph& graph) : graph_(graph) {}

    Result<std::vector<Raw>> Build() {
        const int count = static_cast<int>(graph_.successors.size());
        if (count == 0) return fail("a function has no blocks");
        for (const std::vector<int>& successors : graph_.successors) {
            if (successors.size() > 2) return fail("a block branches more than two ways");
            for (const int successor : successors) {
                if (successor < 0 || successor >= count) return fail("a block branches outside its function");
            }
        }
        Number();
        Dominate();
        children_.resize(Size());
        forward_in_.assign(Size(), 0);
        loop_header_.assign(Size(), false);
        for (const int node : order_) {
            if (node != 0) children_[At(idom_[At(node)])].push_back(node);
            for (const int successor : graph_.successors[At(node)]) {
                if (!IsBackward(node, successor)) {
                    ++forward_in_[At(successor)];
                } else if (Dominates(successor, node)) {
                    loop_header_[At(successor)] = true;
                } else {
                    return fail("a loop is entered at more than one block");
                }
            }
        }
        return DoTree(0);
    }

private:
    static std::size_t At(int node) { return static_cast<std::size_t>(node); }
    std::size_t Size() const { return graph_.successors.size(); }

    // Reverse postorder; unreachable nodes keep -1.
    void Number() {
        index_.assign(Size(), -1);
        std::vector<char> seen(Size(), 0);
        std::vector<std::pair<int, std::size_t>> stack{{0, 0}};
        seen[0] = 1;
        while (!stack.empty()) {
            auto& [node, next] = stack.back();
            const std::vector<int>& successors = graph_.successors[At(node)];
            if (next < successors.size()) {
                const int successor = successors[next++];
                if (seen[At(successor)] == 0) {
                    seen[At(successor)] = 1;
                    stack.emplace_back(successor, 0);
                }
            } else {
                order_.push_back(node);
                stack.pop_back();
            }
        }
        std::reverse(order_.begin(), order_.end());
        for (std::size_t i = 0; i < order_.size(); ++i) index_[At(order_[i])] = static_cast<int>(i);
    }

    // Cooper, Harvey and Kennedy, "A Simple, Fast Dominance Algorithm".
    void Dominate() {
        std::vector<std::vector<int>> predecessors(Size());
        for (const int node : order_) {
            for (const int successor : graph_.successors[At(node)]) predecessors[At(successor)].push_back(node);
        }
        idom_.assign(Size(), -1);
        idom_[0] = 0;
        for (bool changed = true; changed;) {
            changed = false;
            for (const int node : order_) {
                if (node == 0) continue;
                int best = -1;
                for (const int predecessor : predecessors[At(node)]) {
                    if (idom_[At(predecessor)] == -1) continue;
                    best = best == -1 ? predecessor : Intersect(predecessor, best);
                }
                if (idom_[At(node)] != best) {
                    idom_[At(node)] = best;
                    changed = true;
                }
            }
        }
    }

    int Intersect(int a, int b) const {
        while (a != b) {
            while (index_[At(a)] > index_[At(b)]) a = idom_[At(a)];
            while (index_[At(b)] > index_[At(a)]) b = idom_[At(b)];
        }
        return a;
    }

    bool Dominates(int a, int b) const {
        while (index_[At(b)] > index_[At(a)]) b = idom_[At(b)];
        return a == b;
    }

    bool IsBackward(int from, int to) const { return index_[At(to)] <= index_[At(from)]; }
    bool IsMerge(int node) const { return forward_in_[At(node)] >= 2; }

    std::vector<Raw> DoTree(int node) {
        std::vector<int> merges;
        for (const int child : children_[At(node)]) {
            if (IsMerge(child)) merges.push_back(child);
        }
        // The block that ends last is the outermost.
        std::sort(merges.begin(), merges.end(), [&](int a, int b) { return index_[At(a)] > index_[At(b)]; });
        std::vector<Raw> code = NodeWithin(node, merges, 0);
        if (!loop_header_[At(node)]) return code;
        std::vector<Raw> loop(1);
        loop[0].kind = Raw::Kind::kLoop;
        loop[0].id = node;
        loop[0].body = std::move(code);
        return loop;
    }

    std::vector<Raw> NodeWithin(int node, const std::vector<int>& merges, std::size_t next) {
        std::vector<Raw> out(1);
        if (next < merges.size()) {
            out[0].kind = Raw::Kind::kBlock;
            out[0].id = merges[next];
            out[0].body = NodeWithin(node, merges, next + 1);
            std::vector<Raw> follows = DoTree(merges[next]);
            std::move(follows.begin(), follows.end(), std::back_inserter(out));
            return out;
        }
        out[0].id = node;
        const std::vector<int>& successors = graph_.successors[At(node)];
        if (successors.size() == 1) {
            std::vector<Raw> follows = DoBranch(node, successors[0]);
            std::move(follows.begin(), follows.end(), std::back_inserter(out));
        } else if (successors.size() == 2) {
            Raw& branch = out.emplace_back();
            branch.kind = Raw::Kind::kIf;
            branch.id = node;
            branch.body = DoBranch(node, successors[0]);
            branch.otherwise = DoBranch(node, successors[1]);
        }
        return out;
    }

    std::vector<Raw> DoBranch(int from, int to) {
        if (!IsBackward(from, to) && !IsMerge(to)) return DoTree(to);
        std::vector<Raw> jump(1);
        jump[0].kind = Raw::Kind::kJump;
        jump[0].id = IsBackward(from, to) ? ContinueOf(to) : ExitOf(to);
        return jump;
    }

    const FlowGraph& graph_;
    std::vector<int> order_;
    std::vector<int> index_;
    std::vector<int> idom_;
    std::vector<std::vector<int>> children_;
    std::vector<int> forward_in_;
    std::vector<bool> loop_header_;
};

// Turns Raw's jumps to any enclosing label into what SPIR-V has. A jump to
// a block's end is dropped where control gets there anyway, or becomes a
// break of the innermost loop when that loop's end leads there. Any other
// jump remembers its label, breaks, and is taken up again after the loop it
// left; a block left that way from outside a loop becomes a once-block.
class Lowering {
public:
    Result<std::vector<Flow>> Run(const std::vector<Raw>& code) {
        std::vector<Flow> out = Lower(code, {});
        if (failed_) return fail("a branch leaves every block that encloses it");
        return out;
    }

private:
    struct Scope {
        // ContinueOf the loop, or ExitOf the once-block's follower.
        int label = 0;
        // Exits that breaking this scope reaches.
        std::set<int> break_reaches;
        std::set<int> routed;
    };

    static Flow Make(Flow::Kind kind, int id) {
        Flow flow;
        flow.kind = kind;
        flow.id = id;
        return flow;
    }

    std::vector<Flow> Lower(const std::vector<Raw>& code, const std::set<int>& falls_to) {
        static const std::set<int> kNowhere;
        std::vector<Flow> out;
        for (std::size_t i = 0; i < code.size(); ++i) {
            const Raw& raw = code[i];
            const std::set<int>& after = i + 1 == code.size() ? falls_to : kNowhere;
            switch (raw.kind) {
            case Raw::Kind::kNode: out.push_back(Make(Flow::Kind::kNode, raw.id)); break;
            case Raw::Kind::kIf: {
                Flow& branch = out.emplace_back(Make(Flow::Kind::kIf, raw.id));
                branch.body = Lower(raw.body, after);
                branch.otherwise = Lower(raw.otherwise, after);
                break;
            }
            case Raw::Kind::kLoop: Enclose(out, Flow::Kind::kLoop, raw, ContinueOf(raw.id), after); break;
            case Raw::Kind::kBlock: {
                std::set<int> inside = after;
                inside.insert(ExitOf(raw.id));
                if (NeedsOnce(raw)) {
                    Enclose(out, Flow::Kind::kOnce, raw, ExitOf(raw.id), inside);
                } else {
                    std::vector<Flow> body = Lower(raw.body, inside);
                    std::move(body.begin(), body.end(), std::back_inserter(out));
                }
                break;
            }
            case Raw::Kind::kJump: Jump(out, raw.id, after); break;
            }
        }
        return out;
    }

    void Enclose(std::vector<Flow>& out, Flow::Kind kind, const Raw& raw, int label, const std::set<int>& reaches) {
        scopes_.push_back({label, reaches, {}});
        Flow flow = Make(kind, raw.id);
        flow.body = Lower(raw.body, reaches);
        const std::set<int> routed = std::move(scopes_.back().routed);
        scopes_.pop_back();
        out.push_back(std::move(flow));
        for (const int target : routed) {
            Flow& dispatch = out.emplace_back(Make(Flow::Kind::kIfRoute, RouteOf(target)));
            Jump(dispatch.body, target, {});
        }
    }

    void Jump(std::vector<Flow>& out, int label, const std::set<int>& falls_to) {
        if (IsExit(label) && falls_to.contains(label)) return;
        const bool enclosed = std::any_of(scopes_.begin(), scopes_.end(), [label](const Scope& scope) {
            return scope.label == label || scope.break_reaches.contains(label);
        });
        if (!enclosed) {
            if (escaped_ == nullptr) failed_ = true;
            if (escaped_ != nullptr) escaped_->insert(label);
            return;
        }
        Scope& innermost = scopes_.back();
        if (!IsExit(label) && innermost.label == label) {
            out.push_back(Make(Flow::Kind::kContinue, label / 2));
            return;
        }
        if (!innermost.break_reaches.contains(label)) {
            out.push_back(Make(Flow::Kind::kSetRoute, RouteOf(label)));
            innermost.routed.insert(label);
        }
        out.push_back(Make(Flow::Kind::kBreak, innermost.label / 2));
    }

    // Whether a jump to the block's end is left over when the block is not a
    // scope. Only what is inside the block decides it.
    bool NeedsOnce(const Raw& block) {
        const auto known = once_.find(block.id);
        if (known != once_.end()) return known->second;
        std::set<int> escaped;
        std::vector<Scope> scopes;
        std::swap(scopes, scopes_);
        std::set<int>* const outer = std::exchange(escaped_, &escaped);
        Lower(block.body, {ExitOf(block.id)});
        escaped_ = outer;
        std::swap(scopes, scopes_);
        return once_[block.id] = escaped.contains(ExitOf(block.id));
    }

    std::vector<Scope> scopes_;
    std::map<int, bool> once_;
    // Set during NeedsOnce: the labels jumped to that no scope encloses.
    std::set<int>* escaped_ = nullptr;
    bool failed_ = false;
};

}

Result<std::vector<Flow>> Structure(const FlowGraph& graph) {
    NIGHTCAP_TRY(raw, Tree(graph).Build());
    return Lowering().Run(raw);
}

}
