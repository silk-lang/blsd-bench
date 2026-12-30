// RBRAYS1 ray streams and RBHITS1 hit records (spec m2.1 "Ray streams and hit records").
#pragma once

#include <memory>
#include <span>
#include <string>
#include <vector>

#include "tracer.hpp"
#include "vec.hpp"

namespace rayb {

class RayStream {
public:
    static RayStream read(const std::string& path);
    std::span<const Ray> rays() const { return {rays_.get(), count_}; }

private:
    std::unique_ptr<Ray[]> rays_;
    std::size_t count_ = 0;
};

void writeHits(const std::string& path, std::vector<Hit>& hits);

}  // namespace rayb
