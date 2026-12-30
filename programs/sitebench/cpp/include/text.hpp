// Lines, words and hashes.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace siteb {

constexpr bool isSpace(char c) { return c == ' ' || c == '\t'; }
constexpr bool isDigit(char c) { return c >= '0' && c <= '9'; }
constexpr bool isLower(char c) { return c >= 'a' && c <= 'z'; }
constexpr bool isUpper(char c) { return c >= 'A' && c <= 'Z'; }

/// The part between spaces and tabs at the ends.
constexpr std::string_view trim(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    return s;
}
/// The part between spaces at the ends.
constexpr std::string_view trimSpaces(std::string_view s) {
    while (s.starts_with(' ')) s.remove_prefix(1);
    while (s.ends_with(' ')) s.remove_suffix(1);
    return s;
}
constexpr bool isBlank(std::string_view s) { return trim(s).empty(); }

/// Where `part` starts in the text it is a part of.
constexpr std::size_t offsetIn(std::string_view text, std::string_view part) { return static_cast<std::size_t>(part.data() - text.data()); }

/// Without LF, and CR before LF.
std::vector<std::string_view> splitLines(std::string_view text);

/// Calls `use` with every part between separators.
template <typename Use>
void forEachPart(std::string_view s, char separator, Use use) {
    for (;;) {
        const std::size_t end = s.find(separator);
        use(s.substr(0, end));
        if (end == s.npos) return;
        s.remove_prefix(end + 1);
    }
}

/// Where the first bad UTF-8 sequence starts.
std::optional<std::size_t> findInvalidUtf8(std::string_view s);

struct Entry {
    std::string_view key, value;
};
/// `key: value` (m1 front-matter syntax).
std::optional<Entry> parseEntry(std::string_view line);

/// Lowercase letters, digits, `_` and `-`: a part of a page's path, or a template's name.
bool isName(std::string_view s);

/// Adds a number in decimal.
void appendNumber(std::string& out, std::uint64_t n);

/// FNV-1a (m3 section 2).
std::uint64_t hashOf(std::string_view bytes);

}  // namespace siteb
