#include "texture.hpp"

#include <algorithm>

#include "files.hpp"
#include "lines.hpp"

namespace rayb {
namespace {

constexpr int MaxSize = 4096;

bool take(std::string_view& s, std::string_view literal) {
    if (!s.starts_with(literal)) return false;
    s.remove_prefix(literal.size());
    return true;
}

/// [1-9][0-9]{0,3}, or zero.
int takeSize(std::string_view& s) {
    if (s.starts_with('0')) return 0;
    int v = 0;
    for (int n = 0; n < 4 && !s.empty() && isDigit(s[0]); n++) {
        v = v * 10 + (s[0] - '0');
        s.remove_prefix(1);
    }
    return v;
}

}  // namespace

Texture Texture::read(const std::string& path) {
    Texture t;
    t.file_ = readFile(path);
    std::string_view rest = t.file_;
    const auto isHeader = [&] {
        if (!take(rest, "P6\n")) return false;
        t.width_ = takeSize(rest);
        if (t.width_ == 0 || !take(rest, " ")) return false;
        t.height_ = takeSize(rest);
        return t.height_ != 0 && take(rest, "\n255\n");
    };
    if (!isHeader()) throw parseFailure(path, 0, "bad texture header");
    if (t.width_ > MaxSize || t.height_ > MaxSize || rest.size() != static_cast<std::size_t>(t.width_) * static_cast<std::size_t>(t.height_) * 3)
        throw parseFailure(path, 0, "bad texture size");
    t.pixels_ = t.file_.size() - rest.size();
    return t;
}

Vec3 Texture::at(double s, double t) const {
    const auto texel = [](double v, int size) { return std::min(static_cast<int>((v - std::floor(v)) * static_cast<double>(size)), size - 1); };
    const int x = texel(s, width_), y = height_ - 1 - texel(t, height_);
    const char* p = file_.data() + pixels_ + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)) * 3;
    const auto channel = [&](int i) { return static_cast<unsigned char>(p[i]) / 255.0; };
    return {channel(0), channel(1), channel(2)};
}

}  // namespace rayb
