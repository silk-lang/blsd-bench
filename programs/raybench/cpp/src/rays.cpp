#include "rays.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <string_view>

#include "files.hpp"

namespace rayb {
namespace {

constexpr std::uint64_t MaxRays = 100000000;

// In the files, numbers are little-endian.
static_assert(sizeof(Ray) == 48 && sizeof(Hit) == 16);
static_assert(std::endian::native == std::endian::little, "the numbers would need swapping");

struct Header {
    std::array<char, 8> magic;
    std::uint64_t count;
};

std::span<const char> bytes(const auto& v) { return {reinterpret_cast<const char*>(&v), sizeof v}; }

bool isFinite(Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool isGood(const Ray& r) {
    const Vec3 d = r.direction;
    return isFinite(r.origin) && isFinite(d) && !(d.x == 0.0 && d.y == 0.0 && d.z == 0.0);
}

}  // namespace

RayStream RayStream::read(const std::string& path) {
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(std::fopen(path.c_str(), "rb"), std::fclose);
    if (!file) throw ioFailure(path, "cannot read");
    const auto bad = [&] { return std::ferror(file.get()) ? ioFailure(path, "cannot read") : parseFailure(path, 0, "bad ray stream"); };
    Header header;
    if (std::fread(&header, sizeof header, 1, file.get()) != 1) throw bad();
    if (!std::ranges::equal(header.magic, std::string_view("RBRAYS1\n")) || header.count > MaxRays) throw bad();
    RayStream stream;
    stream.count_ = static_cast<std::size_t>(header.count);
    stream.rays_ = std::make_unique_for_overwrite<Ray[]>(stream.count_);
    if (std::fread(stream.rays_.get(), sizeof(Ray), stream.count_, file.get()) != stream.count_) throw bad();
    if (std::fgetc(file.get()) != EOF || std::ferror(file.get())) throw bad();
    if (!std::ranges::all_of(stream.rays(), isGood)) throw bad();
    return stream;
}

void writeHits(const std::string& path, std::vector<Hit>& hits) {
    for (Hit& h : hits)
        if (!h) h.distance = 0.0;
    const Header header{{'R', 'B', 'H', 'I', 'T', 'S', '1', '\n'}, hits.size()};
    writeFile(path, {bytes(header), {reinterpret_cast<const char*>(hits.data()), hits.size() * sizeof(Hit)}});
}

}  // namespace rayb
