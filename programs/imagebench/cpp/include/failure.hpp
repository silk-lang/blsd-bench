// Errors: thrown where they are found, printed once in `main`.
#pragma once

#include <string>
#include <string_view>

namespace imgb {

enum class Exit : int { Usage = 2, Input = 3, Io = 4, Unsupported = 5, Guard = 6 };

struct Failure {
    Exit code;
    std::string message;
};

inline Failure usageFailure(std::string_view what, std::string_view arg = {}) {
    return {Exit::Usage, "usage: " + std::string(what) + std::string(arg)};
}

inline Failure inputFailure(const std::string& path, std::string_view what) {
    return {Exit::Input, "input: " + path + ": " + std::string(what)};
}

inline Failure ioFailure(const std::string& path, std::string_view what) {
    return {Exit::Io, "io: " + path + ": " + std::string(what)};
}

}  // namespace imgb
