// Lines, which keep their LF. The last one may have none.
#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "stream.hpp"

namespace toolb {

/// Reads an input line by line. A line is valid until the next one is read.
class LineReader {
public:
    explicit LineReader(const std::string& name) : input_(name), buffer_(65536) {}
    std::optional<std::string_view> next();

private:
    Input input_;
    std::vector<char> buffer_;
    std::size_t begin_ = 0, end_ = 0;
    bool isAtEnd_ = false;
};

/// Takes a line from the start of a text.
std::optional<std::string_view> takeLine(std::string_view& rest);
std::vector<std::string_view> splitLines(std::string_view text);

constexpr std::string_view withoutLf(std::string_view line) { return line.ends_with('\n') ? line.substr(0, line.size() - 1) : line; }

constexpr bool isBlank(char c) { return c == ' ' || c == '\t'; }
constexpr bool isSpace(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
constexpr bool isDigit(char c) { return c >= '0' && c <= '9'; }
constexpr bool isPrintable(char c) { return c >= 0x20 && c <= 0x7e; }

}  // namespace toolb
