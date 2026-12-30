#include "text.hpp"

#include <algorithm>

namespace siteb {

std::vector<std::string_view> splitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == text.npos ? text.size() : end + 1);
        if (end != text.npos && line.ends_with('\r')) line.remove_suffix(1);
        lines.push_back(line);
    }
    return lines;
}

std::optional<std::size_t> findInvalidUtf8(std::string_view s) {
    const auto at = [&](std::size_t i) { return static_cast<unsigned char>(s[i]); };
    std::size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = at(i);
        if (c < 0x80) {
            i++;
            continue;
        }
        if (c < 0xC2 || c > 0xF4) return i;
        const std::size_t more = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        if (i + more >= s.size()) return i;
        // The second byte rules out long forms, surrogates and what is above U+10FFFF.
        const unsigned char lo = c == 0xE0 ? 0xA0 : c == 0xF0 ? 0x90 : 0x80;
        const unsigned char hi = c == 0xED ? 0x9F : c == 0xF4 ? 0x8F : 0xBF;
        if (at(i + 1) < lo || at(i + 1) > hi) return i;
        for (std::size_t k = 2; k <= more; k++)
            if (at(i + k) < 0x80 || at(i + k) > 0xBF) return i;
        i += more + 1;
    }
    return std::nullopt;
}

std::optional<Entry> parseEntry(std::string_view line) {
    const std::size_t colon = line.find(':');
    if (colon == line.npos || colon == 0) return std::nullopt;
    const std::string_view key = line.substr(0, colon), rest = line.substr(colon + 1);
    const auto isKeyChar = [](char c) { return isLower(c) || isUpper(c) || isDigit(c) || c == '_' || c == '-'; };
    if (!std::ranges::all_of(key, isKeyChar) || (!rest.empty() && !isSpace(rest[0]))) return std::nullopt;
    return Entry{key, trim(rest)};
}

bool isName(std::string_view s) {
    return !s.empty() && std::ranges::all_of(s, [](char c) { return isLower(c) || isDigit(c) || c == '_' || c == '-'; });
}

std::uint64_t hashOf(std::string_view bytes) {
    std::uint64_t h = 0xcbf29ce484222325;
    for (char c : bytes) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3;
    return h;
}

}  // namespace siteb
