// The command line (spec/m1.md section 2).
#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "view.hpp"

namespace imgb {

enum class Command { Gray, Composite, Blur, Histogram, Resize, Transpose, Pipeline, Copy };

std::string_view commandName(Command command);

struct Size {
    std::uint32_t width, height;
};

/// `--test-layout`: where the first pixel sits after a boundary, and how many bytes follow each row.
struct TestLayout {
    std::uint32_t offset, padding;
};

struct Options {
    Command command{};
    std::vector<std::string> inputs;
    std::string out;
    std::optional<Size> size;
    std::optional<TestLayout> layout;
    bool useVector = false;
    bool showTimings = false;
};

/// The options, or nothing if the user asked for help and got it. Throws `Failure`.
std::optional<Options> parseOptions(std::span<char* const> args);

}  // namespace imgb
