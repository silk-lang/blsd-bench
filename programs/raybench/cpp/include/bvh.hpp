// The bounding volume hierarchy (spec m2.1 "BVH").
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "scene.hpp"

namespace rayb {

struct Bounds {
    Vec3 lo, hi;

    void add(const Bounds& other);
};

/// Nodes come in preorder, so the left child of a node is the next one.
struct BvhNode {
    Bounds bounds;
    std::uint32_t link;   // Of an inner node, its right child. Of a leaf, where its primitives start.
    std::uint32_t count;  // Zero for inner nodes.
};

class Bvh {
public:
    Bvh() = default;
    explicit Bvh(const std::vector<Primitive>& primitives);

    std::span<const BvhNode> nodes() const { return nodes_; }
    /// The primitives in the order of the leaves.
    std::span<const std::uint32_t> order() const { return order_; }
    std::size_t leaves() const { return leaves_; }
    std::uint32_t depth() const { return depth_; }
    std::uint64_t digest() const;

private:
    std::vector<BvhNode> nodes_;
    std::vector<std::uint32_t> order_;
    std::size_t leaves_ = 0;
    std::uint32_t depth_ = 0;  // Of the deepest node. The root has 0.
};

}  // namespace rayb
