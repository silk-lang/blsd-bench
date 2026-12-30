#include "bvh.hpp"

#include <algorithm>
#include <bit>
#include <numeric>

namespace rayb {
namespace {

constexpr std::size_t MaxLeaf = 4;

// Of two equal numbers the second one wins, which decides the sign of a zero (spec m2.2).
constexpr double lower(double a, double b) { return a < b ? a : b; }
constexpr double upper(double a, double b) { return a > b ? a : b; }
constexpr Vec3 lower(Vec3 a, Vec3 b) { return {lower(a.x, b.x), lower(a.y, b.y), lower(a.z, b.z)}; }
constexpr Vec3 upper(Vec3 a, Vec3 b) { return {upper(a.x, b.x), upper(a.y, b.y), upper(a.z, b.z)}; }

Bounds boundsOf(const Primitive& p) {
    const auto& c = p.corners;
    if (p.isSphere()) {
        const Vec3 r{p.radius, p.radius, p.radius};
        return {c[0] - r, c[0] + r};
    }
    return {lower(lower(c[0], c[1]), c[2]), upper(upper(c[0], c[1]), c[2])};
}

/// The axis on which the box is longest.
double Vec3::* longestAxis(const Bounds& b) {
    const Vec3 size = b.hi - b.lo;
    double Vec3::*axis = &Vec3::x;
    if (size.y > size.*axis) axis = &Vec3::y;
    if (size.z > size.*axis) axis = &Vec3::z;
    return axis;
}

/// FNV-1a over little-endian numbers.
class Digest {
public:
    void byte(std::uint8_t b) { hash_ = (hash_ ^ b) * 0x100000001b3; }
    template <typename T>
    void number(T v) {
        for (std::size_t i = 0; i < sizeof v; i++) byte(static_cast<std::uint8_t>(v >> (8 * i)));
    }
    void vec(Vec3 v) {
        for (double d : {v.x, v.y, v.z}) number(std::bit_cast<std::uint64_t>(d));
    }
    std::uint64_t value() const { return hash_; }

private:
    std::uint64_t hash_ = 0xcbf29ce484222325;
};

}  // namespace

void Bounds::add(const Bounds& other) {
    lo = lower(lo, other.lo);
    hi = upper(hi, other.hi);
}

Bvh::Bvh(const std::vector<Primitive>& primitives) : order_(primitives.size()) {
    if (primitives.empty()) return;
    std::vector<Bounds> bounds;
    std::vector<Vec3> centers;
    bounds.reserve(primitives.size());
    centers.reserve(primitives.size());
    for (const Primitive& p : primitives) {
        const Bounds& b = bounds.emplace_back(boundsOf(p));
        centers.push_back((b.lo + b.hi) * 0.5);
    }
    std::iota(order_.begin(), order_.end(), 0u);
    nodes_.reserve(primitives.size());

    struct Key {
        double center;
        std::uint32_t id;
    };
    constexpr std::size_t NoParent = SIZE_MAX;
    struct Range {
        std::size_t begin, end;
        std::size_t parent;  // The node that has this range as its right child.
        std::uint32_t depth;
    };
    std::vector<Key> keys;
    std::vector<Range> waiting{{0, primitives.size(), NoParent, 0}};
    while (!waiting.empty()) {
        const Range r = waiting.back();
        waiting.pop_back();
        const std::size_t index = nodes_.size();
        const std::span<std::uint32_t> ids = std::span(order_).subspan(r.begin, r.end - r.begin);
        if (r.parent != NoParent) nodes_[r.parent].link = static_cast<std::uint32_t>(index);
        depth_ = std::max(depth_, r.depth);

        Bounds box = bounds[ids[0]];
        for (std::uint32_t id : ids.subspan(1)) box.add(bounds[id]);
        if (ids.size() <= MaxLeaf) {
            nodes_.push_back({box, static_cast<std::uint32_t>(r.begin), static_cast<std::uint32_t>(ids.size())});
            leaves_++;
            continue;
        }
        nodes_.push_back({box, 0, 0});

        Bounds inner{centers[ids[0]], centers[ids[0]]};
        for (std::uint32_t id : ids.subspan(1)) inner.add({centers[id], centers[id]});
        const auto axis = longestAxis(inner);
        keys.clear();
        for (std::uint32_t id : ids) keys.push_back({centers[id].*axis, id});
        std::ranges::sort(keys, [](const Key& a, const Key& b) { return a.center < b.center || (a.center == b.center && a.id < b.id); });
        std::ranges::transform(keys, ids.begin(), &Key::id);

        const std::size_t middle = r.begin + ids.size() / 2;
        waiting.push_back({middle, r.end, index, r.depth + 1});
        waiting.push_back({r.begin, middle, NoParent, r.depth + 1});  // The next node.
    }
}

std::uint64_t Bvh::digest() const {
    Digest d;
    for (const BvhNode& n : nodes_) {
        d.byte(n.count == 0 ? 0 : 1);
        d.number(n.count == 0 ? n.link : n.count);
        for (std::uint32_t id : order().subspan(n.count == 0 ? 0 : n.link, n.count)) d.number(id);
        d.vec(n.bounds.lo);
        d.vec(n.bounds.hi);
    }
    return d.value();
}

}  // namespace rayb
