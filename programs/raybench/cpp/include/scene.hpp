// What a scene file describes (spec m1.2 "Scene file", spec m2.1 "New scene directives").
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "texture.hpp"
#include "vec.hpp"

namespace rayb {

struct Material {
    enum class Kind { Flat, Diffuse, Mirror, Glass, Textured };
    Kind kind = Kind::Flat;
    Vec3 color{};             // Not of glass and textures.
    double refraction = 1.0;  // Of glass.
    std::size_t texture = 0;  // Of a textured one.
};

/// A sphere or a triangle. Its place in the scene is its number.
struct Primitive {
    std::array<Vec3, 3> corners{};  // Of a sphere, the first is the center.
    double radius = 0.0;            // Above zero for a sphere only.
    std::uint32_t material = 0;
    std::int32_t uvs = -1;          // Texture coordinates of a triangle, if it has any.

    bool isSphere() const { return radius > 0.0; }
};

struct Uv {
    double u, v;
};
using TriangleUvs = std::array<Uv, 3>;

struct Light {
    Vec3 position, intensity;
};

struct CameraSettings {
    Vec3 eye, look, up;
    double fieldOfView;
};

struct Scene {
    int width = 0, height = 0;
    CameraSettings camera{};
    Vec3 background{};
    Vec3 ambient{};
    std::vector<Material> materials;
    std::vector<Texture> textures;
    std::vector<Primitive> primitives;
    std::vector<TriangleUvs> uvs;
    std::vector<Light> lights;
};

inline constexpr std::size_t MaxPrimitives = 1000000;

/// Reads a scene with its meshes and textures.
Scene readScene(const std::string& path);
/// Adds the triangles of an OBJ file (spec m2.1 "OBJ subset").
void addMesh(Scene& scene, const std::string& path, std::uint32_t material);

}  // namespace rayb
