// Textures: strict binary PPM files (spec m3.1 "Textures").
#pragma once

#include <string>

#include "vec.hpp"

namespace rayb {

class Texture {
public:
    static Texture read(const std::string& path);

    /// The color of the nearest texel. The coordinates wrap around.
    Vec3 at(double s, double t) const;

private:
    int width_ = 0, height_ = 0;
    std::string file_;
    std::size_t pixels_ = 0;  // Where they start: three bytes each, rows from top to bottom.
};

}  // namespace rayb
