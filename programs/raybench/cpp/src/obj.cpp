// The OBJ subset: `v`, `vt` and `f` with three corners (spec m2.1 "OBJ subset").
#include <algorithm>
#include <optional>

#include "lines.hpp"
#include "scene.hpp"

namespace rayb {
namespace {

constexpr std::size_t MaxVertices = 10000000;

/// A corner of a face, `a` or `a/ta`, counted from 1.
struct Corner {
    std::uint64_t vertex;
    std::optional<std::uint64_t> uv;
};

std::optional<std::uint64_t> takeIndex(std::string_view& s) {
    std::uint64_t v = 0;
    std::size_t n = 0;
    for (; n < s.size() && isDigit(s[n]); n++) {
        if (n == 10) return std::nullopt;
        v = v * 10 + static_cast<std::uint64_t>(s[n] - '0');
    }
    if (n == 0) return std::nullopt;
    s.remove_prefix(n);
    return v;
}

std::optional<Corner> parseCorner(std::string_view s) {
    const auto vertex = takeIndex(s);
    if (!vertex) return std::nullopt;
    if (s.empty()) return Corner{*vertex, std::nullopt};
    if (s[0] != '/') return std::nullopt;
    s.remove_prefix(1);
    const auto uv = takeIndex(s);
    if (!uv || !s.empty()) return std::nullopt;
    return Corner{*vertex, uv};
}

/// The element that `index` counts from 1, or none.
template <typename T>
const T* element(const std::vector<T>& all, std::uint64_t index) {
    return index >= 1 && index <= all.size() ? &all[index - 1] : nullptr;
}

}  // namespace

void addMesh(Scene& scene, const std::string& path, std::uint32_t material) {
    const std::string text = readFile(path);
    LineReader lines(path, text);
    std::vector<Vec3> vertices;
    std::vector<Uv> uvs;

    const auto face = [&] {
        std::array<Corner, 3> corners;
        for (std::size_t i = 0; i < 3; i++) {
            const auto corner = parseCorner(lines.args()[i]);
            if (!corner) throw lines.failure("bad face reference");
            corners[i] = *corner;
        }
        const bool hasUvs = corners[0].uv.has_value();
        if (std::ranges::any_of(corners, [&](const Corner& c) { return c.uv.has_value() != hasUvs; }))
            throw lines.failure("mixed face reference forms");
        Primitive p{.material = material};
        TriangleUvs t{};
        for (std::size_t i = 0; i < 3; i++) {
            const Vec3* vertex = element(vertices, corners[i].vertex);
            if (!vertex) throw lines.failure("vertex index out of range");
            p.corners[i] = *vertex;
            if (!hasUvs) continue;
            const Uv* uv = element(uvs, *corners[i].uv);
            if (!uv) throw lines.failure("texture index out of range");
            t[i] = *uv;
        }
        if (scene.primitives.size() >= MaxPrimitives) throw lines.failure("too many primitives");
        if (hasUvs) {
            p.uvs = static_cast<std::int32_t>(scene.uvs.size());
            scene.uvs.push_back(t);
        }
        scene.primitives.push_back(p);
    };

    while (lines.next()) {
        if (lines.keyword() == "v") {
            lines.expectArgs(3);
            const auto [x, y, z] = lines.numbers<3>();
            if (vertices.size() >= MaxVertices) throw lines.failure("too many vertices");
            vertices.push_back({x, y, z});
        } else if (lines.keyword() == "vt") {
            lines.expectArgs(2);
            const auto [u, v] = lines.numbers<2>();
            if (uvs.size() >= MaxVertices) throw lines.failure("too many texture coordinates");
            uvs.push_back({u, v});
        } else if (lines.keyword() == "f") {
            lines.expectArgs(3);
            face();
        } else {
            throw lines.failure("unknown statement");
        }
    }
}

}  // namespace rayb
