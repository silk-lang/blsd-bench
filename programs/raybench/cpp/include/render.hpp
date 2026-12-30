// Images (spec m3.1 "Sampling", "Parallel rendering"): threads take tiles of 16x16 pixels until none is left.
#pragma once

#include <cstdint>
#include <vector>

#include "scene.hpp"
#include "shade.hpp"
#include "tracer.hpp"

namespace rayb {

struct RenderOptions {
    int samples = 1, bounces = 0, workers = 1;
    std::uint64_t seed = 1;
};

struct Rendering {
    std::vector<char> rgb;  // Three bytes per pixel, rows from top to bottom.
    RayCounts rays;
    Counters counters;
    std::vector<std::uint64_t> tiles;  // How many each worker did.
};

Rendering render(const Scene& scene, const Tracer& tracer, const RenderOptions& options);

}  // namespace rayb
