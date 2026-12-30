#include "tracer.hpp"

#include <algorithm>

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

/// One over each part, or zero where that is not a number.
Vec3 inverted(Vec3 v) {
    const auto invert = [](double d) { return d != 0.0 ? 1.0 / d : 0.0; };
    return {invert(v.x), invert(v.y), invert(v.z)};
}

/// Sets `t` to where the ray enters the box. `inverse` is that of its direction.
inline bool hitBox(const Bounds& b, const Ray& ray, const Vec3& inverse, double limit, double& t) {
    double nearest = MinDistance, farthest = limit * Robust;
    for (double Vec3::*axis : {&Vec3::x, &Vec3::y, &Vec3::z}) {
        const double origin = ray.origin.*axis, lo = b.lo.*axis, hi = b.hi.*axis;
        if (ray.direction.*axis == 0.0) {
            if (origin < lo || origin > hi) return false;
            continue;
        }
        const double t1 = (lo - origin) * inverse.*axis, t2 = (hi - origin) * inverse.*axis;
        const double in = t1 > t2 ? t2 : t1, out = t1 > t2 ? t1 : t2;
        nearest = std::max(nearest, in);
        farthest = std::min(farthest, out * Robust);
        if (nearest > farthest) return false;
    }
    t = nearest;
    return true;
}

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
    const Vec3 inverse = inverted(ray.direction);
    TraceState::Pending* const stack = state.stack.data();
    TraceState::Pending* top = stack;
    Counters counters;
    double entry = 0.0;
    counters.boxes++;
    if (hitBox(nodes_[0].bounds, ray, inverse, best.distance, entry)) *top++ = {0, entry};
    while (top != stack) {
        top--;
        if (top->distance > best.distance * Robust) continue;
        counters.nodes++;
        const std::uint32_t index = top->node;
        const BvhNode& node = nodes_[index];
        if (node.count > 0) {
            const Shape* shapes = &leafShapes_[node.link];
            for (std::uint32_t i = 0; i < node.count; i++) {
                double t;
                counters.primitives++;
                if (hitShape(shapes[i], ray, best.distance, t) && (t < best.distance || shapes[i].id < best.id)) best = {shapes[i].id, t};
            }
            continue;
        }
        const std::uint32_t left = index + 1, right = node.link;
        double leftEntry, rightEntry;
        counters.boxes += 2;
        const bool hitsLeft = hitBox(nodes_[left].bounds, ray, inverse, best.distance, leftEntry);
        const bool hitsRight = hitBox(nodes_[right].bounds, ray, inverse, best.distance, rightEntry);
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
