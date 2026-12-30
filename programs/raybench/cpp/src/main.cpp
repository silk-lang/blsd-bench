// rayb, the C++ port of Raybench (spec m1.2 and m2.1 "Command line", spec m4.1 "--timings").
#include <array>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <limits>
#include <new>
#include <vector>

#include "bvh.hpp"
#include "files.hpp"
#include "options.hpp"
#include "rays.hpp"
#include "render.hpp"
#include "scene.hpp"
#include "tracer.hpp"

namespace rayb {
namespace {

/// The time of each stage, for `--timings`.
class Timings {
public:
    enum Stage { Parse, Build, Work, Write };

    /// The time since the last call belongs to this stage.
    void lap(Stage stage) {
        const auto now = Clock::now();
        ms_[stage] += std::chrono::duration<double, std::milli>(now - last_).count();
        last_ = now;
    }
    void print() const {
        std::fprintf(stderr, "timings parse_ms=%.3f build_ms=%.3f work_ms=%.3f write_ms=%.3f\n", ms_[Parse], ms_[Build], ms_[Work], ms_[Write]);
    }

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point last_ = Clock::now();
    std::array<double, 4> ms_{};
};

void renderCommand(Args args) {
    Timings timings;
    std::string out;
    bool showStats = false, showTimings = false;
    std::uint64_t workers = 1, samples = 1, bounces = 0;
    RenderOptions options;
    parseArgs("render", args, 1, {
        {"--out", out},
        {"--workers", workers, 1, 64},
        {"--spp", samples, 1, 1024},
        {"--depth", bounces, 0, 16},
        {"--seed", options.seed, 0, std::numeric_limits<std::uint64_t>::max()},
        {"--stats", showStats},
        {"--timings", showTimings},
    });
    options.workers = static_cast<int>(workers);
    options.samples = static_cast<int>(samples);
    options.bounces = static_cast<int>(bounces);
    const Scene scene = readScene(std::string(args[0]));
    timings.lap(Timings::Parse);
    const Bvh bvh(scene.primitives);
    const Tracer tracer(scene.primitives, &bvh);
    timings.lap(Timings::Build);
    const Rendering r = render(scene, tracer, options);
    timings.lap(Timings::Work);
    writeFile(out, {"P6\n" + std::to_string(scene.width) + " " + std::to_string(scene.height) + "\n255\n", r.rgb});
    timings.lap(Timings::Write);
    if (showStats) {
        std::fprintf(stderr, "stats rays=%" PRIu64 " shadow=%" PRIu64 " secondary=%" PRIu64 " nodes=%" PRIu64 " boxes=%" PRIu64 " prims=%" PRIu64 "\n",
                     r.rays.primary, r.rays.shadow, r.rays.secondary, r.counters.nodes, r.counters.boxes, r.counters.primitives);
        std::fprintf(stderr, "workers %zu tiles", r.tiles.size());
        for (std::uint64_t n : r.tiles) std::fprintf(stderr, " %" PRIu64, n);
        std::fputc('\n', stderr);
    }
    if (showTimings) timings.print();
}

void buildCommand(Args args) {
    Timings timings;
    std::string out;
    bool showStats = false, showTimings = false;
    parseArgs("build", args, 1, {{"--out", out}, {"--stats", showStats}, {"--timings", showTimings}});
    const Scene scene = readScene(std::string(args[0]));
    timings.lap(Timings::Parse);
    const Bvh bvh(scene.primitives);
    timings.lap(Timings::Build);
    std::array<char, 512> text;
    const int length = std::snprintf(text.data(), text.size(),
                                     "raybench-bvh 1\nprimitives %zu\nnodes %zu\nleaves %zu\ndepth %" PRIu32 "\ndigest %016" PRIx64 "\n",
                                     scene.primitives.size(), bvh.nodes().size(), bvh.leaves(), bvh.depth(), bvh.digest());
    writeFile(out, {std::span(text).first(static_cast<std::size_t>(length))});
    timings.lap(Timings::Write);
    if (showStats) std::fprintf(stderr, "stats primitives=%zu nodes=%zu\n", scene.primitives.size(), bvh.nodes().size());
    if (showTimings) timings.print();
}

void traceCommand(Args args) {
    Timings timings;
    std::string out;
    bool testAll = false, showStats = false, showTimings = false;
    parseArgs("trace", args, 2, {{"--out", out}, {"--mode", testAll, "bvh", "brute"}, {"--stats", showStats}, {"--timings", showTimings}});
    const Scene scene = readScene(std::string(args[0]));
    const RayStream stream = RayStream::read(std::string(args[1]));
    timings.lap(Timings::Parse);
    const Bvh bvh = testAll ? Bvh() : Bvh(scene.primitives);
    const Tracer tracer(scene.primitives, testAll ? nullptr : &bvh);
    timings.lap(Timings::Build);
    TraceState state = tracer.newState();
    std::vector<Hit> hits;
    hits.reserve(stream.rays().size());
    std::size_t count = 0;
    for (const Ray& ray : stream.rays()) {
        const Hit& hit = hits.emplace_back(testAll ? tracer.closestOfAll(state, ray) : tracer.closest(state, ray));
        if (hit) count++;
    }
    timings.lap(Timings::Work);
    writeHits(out, hits);
    timings.lap(Timings::Write);
    if (showStats) {
        const Counters& c = state.counters;
        std::fprintf(stderr, "stats rays=%zu hits=%zu nodes=%" PRIu64 " boxes=%" PRIu64 " prims=%" PRIu64 "\n", hits.size(), count, c.nodes, c.boxes, c.primitives);
    }
    if (showTimings) timings.print();
}

void run(Args args) {
    if (args.empty()) throw usageFailure("rayb render|build|trace ...");
    const std::string_view command = args[0];
    args = args.subspan(1);
    if (command == "render") renderCommand(args);
    else if (command == "build") buildCommand(args);
    else if (command == "trace") traceCommand(args);
    else throw usageFailure("unknown command ", command);
}

int fail(const Failure& f) {
    std::fprintf(stderr, "rayb: error: %s\n", f.message.c_str());
    return static_cast<int>(f.code);
}

}  // namespace
}  // namespace rayb

int main(int argc, char** argv) {
    const std::vector<std::string_view> args(argv + (argc > 0 ? 1 : 0), argv + argc);
    try {
        rayb::run(args);
    } catch (const rayb::Failure& f) {
        return rayb::fail(f);
    } catch (const std::bad_alloc&) {
        return rayb::fail({rayb::Exit::Io, "io: out of memory"});
    }
    return 0;
}
