#include "render.hpp"

#include <algorithm>
#include <atomic>
#include <system_error>
#include <thread>

namespace rayb {
namespace {

constexpr int TileSize = 16;

// ---------------------------------------------------------------- camera (spec m1.1 "Camera and primary rays")

/// The tangent of half an angle in degrees, from the same series everywhere.
double tanOfHalf(double degrees) {
    constexpr int Terms = 10;
    const double x = degrees * (Pi / 360.0);
    const double x2 = x * x;
    std::array<double, Terms + 1> sine{1.0}, cosine{1.0};
    for (int k = 1; k <= Terms; k++) {
        const auto i = static_cast<std::size_t>(k);
        sine[i] = sine[i - 1] / static_cast<double>(-(2 * k * (2 * k + 1)));
        cosine[i] = cosine[i - 1] / static_cast<double>(-((2 * k - 1) * 2 * k));
    }
    double s = sine[Terms], c = cosine[Terms];
    for (std::size_t i = Terms; i-- > 0;) {
        s = s * x2 + sine[i];
        c = c * x2 + cosine[i];
    }
    return (x * s) / c;
}

class Camera {
public:
    explicit Camera(const Scene& scene)
        : eye_(scene.camera.eye), w_(normalize(scene.camera.eye - scene.camera.look)), u_(normalize(cross(scene.camera.up, w_))),
          v_(cross(w_, u_)), h_(tanOfHalf(scene.camera.fieldOfView)), width_(scene.width), height_(scene.height), aspect_(width_ / height_) {}

    /// Through a point of the pixel in column `i` and row `j`.
    Ray ray(int i, int j, double x, double y) const {
        const double px = (((2.0 * (static_cast<double>(i) + x)) / width_) - 1.0) * h_ * aspect_;
        const double py = (1.0 - ((2.0 * (static_cast<double>(j) + y)) / height_)) * h_;
        return {eye_, normalize((u_ * px + v_ * py) - w_)};
    }

private:
    Vec3 eye_, w_, u_, v_;
    double h_, width_, height_, aspect_;
};

// ---------------------------------------------------------------- sampling (spec m3.1 "Sampling")

constexpr std::uint64_t mix(std::uint64_t z) {
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) * 0x94d049bb133111eb;
    return z ^ (z >> 31);
}

/// A number from 0 up to 1 that depends on the arguments only.
double random(std::uint64_t seed, std::uint64_t pixel, std::uint64_t sample, std::uint64_t dimension) {
    const std::uint64_t h = mix(mix(seed + 0x9e3779b97f4a7c15) ^ pixel);
    return static_cast<double>(mix(h ^ ((sample << 8) | dimension)) >> 11) * 0x1p-53;
}

char quantize(double x) {
    const double y = x < 0.0 ? 0.0 : x > 1.0 ? 1.0 : x;
    return static_cast<char>(static_cast<unsigned char>(std::floor(255.0 * y + 0.5)));
}

// ---------------------------------------------------------------- threads

class Job {
public:
    Job(const Scene& scene, const RenderOptions& options, char* rgb)
        : scene_(scene), options_(options), camera_(scene), rgb_(rgb), columns_(tilesFor(scene.width)), tiles_(columns_ * tilesFor(scene.height)) {}

    /// Renders tiles as long as there are any, and returns how many.
    std::uint64_t work(Shader& shader) {
        for (std::uint64_t done = 0;; done++) {
            const int tile = next_.fetch_add(1, std::memory_order_relaxed);
            if (tile >= tiles_) return done;
            const int x = tile % columns_ * TileSize, y = tile / columns_ * TileSize;
            const int right = std::min(x + TileSize, scene_.width), bottom = std::min(y + TileSize, scene_.height);
            for (int j = y; j < bottom; j++)
                for (int i = x; i < right; i++) pixel(shader, i, j);
        }
    }

private:
    static int tilesFor(int pixels) { return (pixels + TileSize - 1) / TileSize; }

    void pixel(Shader& shader, int i, int j) const {
        const std::uint64_t index = static_cast<std::uint64_t>(j) * static_cast<std::uint64_t>(scene_.width) + static_cast<std::uint64_t>(i);
        Vec3 sum{};
        for (int s = 0; s < options_.samples; s++) {
            const auto place = [&](std::uint64_t dimension) {
                return options_.samples == 1 ? 0.5 : random(options_.seed, index, static_cast<std::uint64_t>(s), dimension);
            };
            sum += shader.primary(camera_.ray(i, j, place(0), place(1)), options_.bounces);
        }
        const Vec3 mean = sum / static_cast<double>(options_.samples);
        char* p = rgb_ + index * 3;
        p[0] = quantize(mean.x);
        p[1] = quantize(mean.y);
        p[2] = quantize(mean.z);
    }

    const Scene& scene_;
    const RenderOptions& options_;
    Camera camera_;
    char* rgb_;
    int columns_, tiles_;
    std::atomic<int> next_ = 0;
};

}  // namespace

Rendering render(const Scene& scene, const Tracer& tracer, const RenderOptions& options) {
    const auto workers = static_cast<std::size_t>(options.workers);
    Rendering result;
    result.rgb.resize(static_cast<std::size_t>(scene.width) * static_cast<std::size_t>(scene.height) * 3);
    result.tiles.resize(workers);
    Job job(scene, options, result.rgb.data());
    std::vector<Shader> shaders;
    shaders.reserve(workers);
    for (std::size_t w = 0; w < workers; w++) shaders.emplace_back(scene, tracer);
    {
        std::vector<std::jthread> threads;
        try {
            for (std::size_t w = 0; w < workers; w++) threads.emplace_back([&, w] { result.tiles[w] = job.work(shaders[w]); });
        } catch (const std::system_error&) {
            // The threads that did start do the work of the others, too.
            if (threads.empty()) result.tiles[0] = job.work(shaders[0]);
        }
    }
    for (const Shader& s : shaders) {
        result.rays.primary += s.rays().primary;
        result.rays.shadow += s.rays().shadow;
        result.rays.secondary += s.rays().secondary;
        result.counters += s.counters();
    }
    return result;
}

}  // namespace rayb
