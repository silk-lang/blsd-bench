// Errors, and whole files.
#pragma once

#include <initializer_list>
#include <span>
#include <string>
#include <string_view>

namespace rayb {

enum class Exit : int { Usage = 2, Parse = 3, Io = 4 };

/// Thrown where a problem shows up and printed by `main`.
struct Failure {
    Exit code;
    std::string message;
};

inline Failure usageFailure(std::string_view what, std::string_view arg = {}) {
    return {Exit::Usage, "usage: " + std::string(what) + std::string(arg)};
}
inline Failure ioFailure(const std::string& path, std::string_view what) {
    return {Exit::Io, "io: " + path + ": " + std::string(what)};
}
inline Failure parseFailure(const std::string& path, long line, std::string_view what) {
    return {Exit::Parse, "parse: " + path + ":" + std::to_string(line) + ": " + std::string(what)};
}

inline constexpr std::size_t MaxFile = std::size_t{64} * 1024 * 1024;

/// Reads a scene, a mesh or a texture. Of a file that is too large, it reads one byte more than allowed.
std::string readFile(const std::string& path);
/// Writes the parts one after the other. If that fails, no file stays.
void writeFile(const std::string& path, std::initializer_list<std::span<const char>> parts);

}  // namespace rayb
