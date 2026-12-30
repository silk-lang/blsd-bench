// The light along a ray: Lambert, ambient light, hard shadows, mirrors and glass (spec m3.1 "trace(o, d, k)").
#pragma once

#include <cstdint>

#include "scene.hpp"
#include "tracer.hpp"

namespace rayb {

struct RayCounts {
    std::uint64_t primary = 0, shadow = 0, secondary = 0;
};

/// One per thread.
class Shader {
public:
    Shader(const Scene& scene, const Tracer& tracer) : scene_(scene), tracer_(tracer), state_(tracer.newState()) {}

    /// The light that comes back along a ray from the camera.
    Vec3 primary(const Ray& ray, int bounces) {
        rays_.primary++;
        return trace(ray, bounces);
    }

    const RayCounts& rays() const { return rays_; }
    const Counters& counters() const { return state_.counters; }

private:
    struct Surface {
        Vec3 point, normal;    // The normal is on the side of the ray.
        Vec3 geometricNormal;
        bool isFront;
    };

    Vec3 trace(const Ray& ray, int bounces);
    Vec3 follow(const Ray& ray, int bounces) {
        rays_.secondary++;
        return trace(ray, bounces - 1);
    }
    Surface surfaceAt(const Ray& ray, const Hit& hit) const;
    Vec3 textureColor(const Ray& ray, const Hit& hit, const Surface& surface) const;
    Vec3 light(const Surface& surface, Vec3 color);
    Vec3 refract(const Ray& ray, const Surface& surface, double refraction, int bounces);

    const Scene& scene_;
    const Tracer& tracer_;
    TraceState state_;
    RayCounts rays_;
};

}  // namespace rayb
