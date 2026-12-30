#include "shade.hpp"

namespace rayb {
namespace {

/// How far new rays start from a surface.
constexpr double Offset = 1e-6;
/// A factor for the ambient light (spec m4.1 edit "ambient").
constexpr double AmbientGain = 1.0;

Vec3 reflect(Vec3 d, Vec3 n) { return normalize(d - n * (2.0 * dot(d, n))); }

}  // namespace

Shader::Surface Shader::surfaceAt(const Ray& ray, const Hit& hit) const {
    const Shape& shape = tracer_.shape(hit.id);
    const Vec3 point = ray.origin + ray.direction * hit.distance;
    const Vec3 normal = normalize(shape.isSphere() ? point - shape.origin : cross(shape.edge1, shape.edge2));
    const bool isFront = dot(ray.direction, normal) < 0.0;
    return {point, isFront ? normal : -normal, normal, isFront};
}

Vec3 Shader::textureColor(const Ray& ray, const Hit& hit, const Surface& surface) const {
    const Primitive& p = scene_.primitives[static_cast<std::size_t>(hit.id)];
    const Texture& texture = scene_.textures[scene_.materials[p.material].texture];
    if (p.isSphere()) return texture.at(0.5 + surface.geometricNormal.x * 0.5, 0.5 + surface.geometricNormal.y * 0.5);
    const auto [u, v] = barycentric(tracer_.shape(hit.id), ray);
    if (p.uvs < 0) return texture.at(u, v);
    const TriangleUvs& t = scene_.uvs[static_cast<std::size_t>(p.uvs)];
    const double w = (1.0 - u) - v;
    return texture.at((t[0].u * w + t[1].u * u) + t[2].u * v, (t[0].v * w + t[1].v * u) + t[2].v * v);
}

Vec3 Shader::light(const Surface& surface, Vec3 color) {
    Vec3 sum = color * scene_.ambient * AmbientGain;
    const Vec3 start = surface.point + surface.normal * Offset;
    for (const Light& l : scene_.lights) {
        const Vec3 to = l.position - surface.point;
        const double squared = dot(to, to);
        const double distance = std::sqrt(squared);
        if (distance == 0.0) continue;
        const Vec3 direction = to / distance;
        const double cosine = dot(surface.normal, direction);
        if (cosine <= 0.0) continue;
        rays_.shadow++;
        if (tracer_.closest(state_, {start, direction}, distance)) continue;
        sum += color * (l.intensity * (cosine / squared));
    }
    return sum;
}

Vec3 Shader::refract(const Ray& ray, const Surface& surface, double refraction, int bounces) {
    const Vec3 d = ray.direction, n = surface.normal;
    const double eta = surface.isFront ? 1.0 / refraction : refraction;
    const double cosine = -dot(d, n);
    const double k = 1.0 - (eta * eta) * (1.0 - cosine * cosine);
    if (k < 0.0) return follow({surface.point + n * Offset, reflect(d, n)}, bounces);
    const Vec3 inside = normalize(d * eta + n * (eta * cosine - std::sqrt(k)));
    return follow({surface.point + n * -Offset, inside}, bounces);
}

Vec3 Shader::trace(const Ray& ray, int bounces) {
    const Hit hit = tracer_.closest(state_, ray);
    if (!hit) return scene_.background;
    const Material& m = scene_.materials[scene_.primitives[static_cast<std::size_t>(hit.id)].material];
    if (m.kind == Material::Kind::Flat) return m.color;
    const Surface surface = surfaceAt(ray, hit);
    if (m.kind == Material::Kind::Diffuse) return light(surface, m.color);
    if (m.kind == Material::Kind::Textured) return light(surface, textureColor(ray, hit, surface));
    if (bounces == 0) return {};
    if (m.kind == Material::Kind::Glass) return refract(ray, surface, m.refraction, bounces);
    return m.color * follow({surface.point + surface.normal * Offset, reflect(ray.direction, surface.normal)}, bounces);
}

}  // namespace rayb
