// What a ray hits first (spec m2.1 "Intersection", "Traversal").
#pragma once

#include <cstdint>
#include <vector>

#include "bvh.hpp"
#include "scene.hpp"
#include "vec.hpp"

namespace rayb {

inline constexpr double MinDistance = 1e-9;
inline constexpr double MaxDistance = 1e30;

struct Counters {
    std::uint64_t nodes = 0, boxes = 0, primitives = 0;

    Counters& operator+=(const Counters& other) {
        nodes += other.nodes;
        boxes += other.boxes;
        primitives += other.primitives;
        return *this;
    }
};

struct Hit {
    std::int64_t id = -1;  // Negative if there is none.
    double distance = MaxDistance;

    explicit operator bool() const { return id >= 0; }
};

/// A primitive made ready for the tests.
struct Shape {
    Vec3 origin;        // The center, or the first corner.
    Vec3 edge1, edge2;  // From there to the others.
    double radius;      // Above zero for a sphere only.
    std::int32_t id;

    bool isSphere() const { return radius > 0.0; }
};

/// The memory of one thread.
struct TraceState {
    struct Pending {
        std::uint32_t node;
        double distance;
    };
    std::vector<Pending> stack;
    Counters counters;
};

/// All threads share one of these.
class Tracer {
public:
    /// Without a hierarchy, only `closestOfAll` works.
    Tracer(const std::vector<Primitive>& primitives, const Bvh* bvh);

    TraceState newState() const { return {std::vector<TraceState::Pending>(stackSize_), {}}; }

    /// The closest hit up to a distance, through the hierarchy.
    Hit closest(TraceState& state, const Ray& ray, double limit = MaxDistance) const;
    /// The same from testing every primitive.
    Hit closestOfAll(TraceState& state, const Ray& ray) const;

    const Shape& shape(std::int64_t id) const { return shapes_[static_cast<std::size_t>(id)]; }

private:
    std::span<const BvhNode> nodes_;
    std::vector<Shape> shapes_, leafShapes_;  // By number, and in the order of the leaves.
    std::size_t stackSize_ = 1;
};

/// Where on a triangle a ray hits that is known to do so.
Uv barycentric(const Shape& triangle, const Ray& ray);

}  // namespace rayb
