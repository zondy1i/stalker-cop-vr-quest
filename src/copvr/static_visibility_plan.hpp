#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace copvr {
// Shares immutable hierarchy structure, never a visibility/LOD/HOM decision.
template<class Visual, std::size_t MaxDepth = 128, std::size_t MaxNodes = 131072>
class StaticVisibilityPlan {
    static_assert(MaxDepth > 0 && MaxDepth <= 65535 && MaxNodes > 0 && MaxNodes <= 0xffffffffu);
public:
    struct Node {
        Visual* visual{};
        std::uint32_t end{};
        std::uint16_t depth{};
        bool hierarchy{};
    };
    struct State { std::uint32_t planes; bool full; };
private:
    std::vector<Node> nodes_;
    Visual* root_{};
    bool prepared_{}, valid_{};
    template<class Expand, class Children>
    bool append(Visual* visual, std::size_t depth, Expand& expand, Children& children) {
        if (!visual || depth >= MaxDepth || nodes_.size() >= MaxNodes) return false;
        const auto index = nodes_.size();
        const bool hierarchy = expand(visual);
        nodes_.push_back({visual, 0, static_cast<std::uint16_t>(depth), hierarchy});
        if (hierarchy)
            for (auto* child : children(visual))
                if (!append(child, depth + 1, expand, children)) return false;
        nodes_[index].end = static_cast<std::uint32_t>(nodes_.size());
        return true;
    }
public:
    template<class Expand, class Children>
    bool prepare(Visual* root, Expand expand, Children children) {
        if (prepared_ && root_ == root) return valid_;
        nodes_.clear(); root_ = root; prepared_ = true;
        valid_ = append(root, 0, expand, children);
        if (!valid_) nodes_.clear();
        return valid_;
    }
    std::size_t size() const { return nodes_.size(); }
    std::size_t bytes() const { return nodes_.capacity() * sizeof(Node); }
    bool ready(Visual* root) const { return prepared_ && valid_ && root_ == root; }
    // classify returns 0=hidden, 1=partial, 2=full, with original side effects.
    template<class Classify, class Leaf>
    void walk(std::uint32_t planes, Classify classify, Leaf leaf) const {
        std::array<State, MaxDepth + 1> states;
        states[0] = {planes, false};
        for (std::size_t i = 0; i < nodes_.size();) {
            const auto& node = nodes_[i];
            auto state = states[node.depth];
            if (!node.hierarchy) {
                leaf(node.visual, state.full, state.planes);
                ++i;
                continue;
            }
            const auto visibility = classify(node.visual, state.full, state.planes);
            if (visibility == 0) { i = node.end; continue; }
            states[node.depth + 1] = {state.planes, visibility == 2};
            ++i;
        }
    }
};
}
