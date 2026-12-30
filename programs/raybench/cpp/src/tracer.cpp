#include "tracer.hpp"

#include <utility>

namespace rayb {
namespace {

/// Slack, so that no box loses a hit on its surface.
constexpr double Robust = 1.000000001;

bool isWithin(double t, double limit) { return t > MinDistance && t <= limit; }

/// Each of these sets `t` to the distance of a hit.
inline bool hitSphere(const Shape& s, const Ray& ray, double limit, double& t) {
    const Vec3 oc = ray.origin - s.origin;
    const double b = dot(oc, ray.direction);
    const double c = dot(oc, oc) - s.radius * s.radius;
    const double discriminant = b * b - c;
    if (discriminant < 0.0) return false;
    const double root = std::sqrt(discriminant);
    t = -b - root;
    if (isWithin(t, limit)) return true;
    t = -b + root;
    return isWithin(t, limit);
}

/// Möller and Trumbore, from both sides.
inline bool hitTriangle(const Shape& s, const Ray& ray, double limit, double& t) {
    const Vec3 p = cross(ray.direction, s.edge2);
    const double determinant = dot(s.edge1, p);
    if (determinant == 0.0) return false;
    const double inverse = 1.0 / determinant;
    const Vec3 from = ray.origin - s.origin;
    const double u = dot(from, p) * inverse;
    if (u < 0.0 || u > 1.0) return false;
    const Vec3 q = cross(from, s.edge1);
    const double v = dot(ray.direction, q) * inverse;
    if (v < 0.0 || u + v > 1.0) return false;
    t = dot(s.edge2, q) * inverse;
    return isWithin(t, limit);
}

inline bool hitShape(const Shape& s, const Ray& ray, double limit, double& t) {
    return s.isSphere() ? hitSphere(s, ray, limit, t) : hitTriangle(s, ray, limit, t);
}

/// A ray with what the box tests need of it.
struct BoxTester {
    Vec3 origin, direction, inverse;

    explicit BoxTester(const Ray& ray) : origin(ray.origin), direction(ray.direction) {
        const auto invert = [](double d) { return d != 0.0 ? 1.0 / d : 0.0; };
        inverse = {invert(direction.x), invert(direction.y), invert(direction.z)};
    }

    /// Sets `t` to where the ray enters the box.
    bool hits(const Bounds& b, double limit, double& t) const {
        double nearest = MinDistance, farthest = limit * Robust;
        const auto clip = [&](double o, double d, double inv, double lo, double hi) {
            if (d == 0.0) return !(o < lo || o > hi);
            double t1 = (lo - o) * inv, t2 = (hi - o) * inv;
            if (t1 > t2) std::swap(t1, t2);
            t2 = t2 * Robust;
            if (t1 > nearest) nearest = t1;
            if (t2 < farthest) farthest = t2;
            return !(nearest > farthest);
        };
        if (!clip(origin.x, direction.x, inverse.x, b.lo.x, b.hi.x)) return false;
        if (!clip(origin.y, direction.y, inverse.y, b.lo.y, b.hi.y)) return false;
        if (!clip(origin.z, direction.z, inverse.z, b.lo.z, b.hi.z)) return false;
        t = nearest;
        return true;
    }
};

}  // namespace

Tracer::Tracer(const std::vector<Primitive>& primitives, const Bvh* bvh) {
    shapes_.reserve(primitives.size());
    for (const Primitive& p : primitives) {
        const auto& c = p.corners;
        const Vec3 zero{};
        shapes_.push_back({c[0], p.isSphere() ? zero : c[1] - c[0], p.isSphere() ? zero : c[2] - c[0], p.radius, static_cast<std::int32_t>(shapes_.size())});
    }
    if (!bvh) return;
    nodes_ = bvh->nodes();
    stackSize_ = std::size_t{bvh->depth()} + 2;  // One waiting sibling per level, and one more.
    leafShapes_.reserve(shapes_.size());
    for (std::uint32_t id : bvh->order()) leafShapes_.push_back(shapes_[id]);
}

Hit Tracer::closest(TraceState& state, const Ray& ray, double limit) const {
    Hit best{-1, limit};
    if (nodes_.empty()) return best;
    const BoxTester box(ray);
    TraceState::Pending* const stack = state.stack.data();
    TraceState::Pending* top = stack;
    Counters counters;
    double entry = 0.0;
    counters.boxes++;
    if (box.hits(nodes_[0].bounds, best.distance, entry)) *top++ = {0, entry};
    while (top != stack) {
        const TraceState::Pending next = *--top;
        if (next.distance > best.distance * Robust) continue;
        counters.nodes++;
        const BvhNode& node = nodes_[next.node];
        if (node.count > 0) {
            const Shape* shapes = &leafShapes_[node.link];
            for (std::uint32_t i = 0; i < node.count; i++) {
                double t;
                counters.primitives++;
                if (hitShape(shapes[i], ray, best.distance, t) && (t < best.distance || shapes[i].id < best.id)) best = {shapes[i].id, t};
            }
            continue;
        }
        const std::uint32_t left = next.node + 1, right = node.link;
        double leftEntry, rightEntry;
        counters.boxes += 2;
        const bool hitsLeft = box.hits(nodes_[left].bounds, best.distance, leftEntry);
        const bool hitsRight = box.hits(nodes_[right].bounds, best.distance, rightEntry);
        // The closer one goes on top.
        if (hitsLeft && hitsRight && !(rightEntry < leftEntry)) {
            *top++ = {right, rightEntry};
            *top++ = {left, leftEntry};
        } else {
            if (hitsLeft) *top++ = {left, leftEntry};
            if (hitsRight) *top++ = {right, rightEntry};
        }
    }
    state.counters += counters;
    return best;
}

Hit Tracer::closestOfAll(TraceState& state, const Ray& ray) const {
    Hit best;
    for (const Shape& s : shapes_) {
        double t;
        if (hitShape(s, ray, best.distance, t) && (t < best.distance || s.id < best.id)) best = {s.id, t};
    }
    state.counters.primitives += shapes_.size();
    return best;
}

Uv barycentric(const Shape& s, const Ray& ray) {
    const Vec3 p = cross(ray.direction, s.edge2);
    const double inverse = 1.0 / dot(s.edge1, p);
    const Vec3 from = ray.origin - s.origin;
    return {dot(from, p) * inverse, dot(ray.direction, cross(from, s.edge1)) * inverse};
}

}  // namespace rayb
