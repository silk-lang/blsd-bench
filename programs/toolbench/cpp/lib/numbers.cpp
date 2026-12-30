#include "numbers.hpp"

#include <array>
#include <charconv>

#include "diag.hpp"
#include "lines.hpp"

namespace toolb {

std::optional<std::int64_t> parseCount(std::string_view s) {
    if (s.empty() || s.size() > 18) return std::nullopt;
    std::int64_t v = 0;
    for (char c : s) {
        if (!isDigit(c)) return std::nullopt;
        v = v * 10 + (c - '0');
    }
    return v;
}

std::optional<std::int64_t> parseInteger(std::string_view s) {
    const bool isNegative = s.starts_with('-');
    const auto v = parseCount(s.substr(isNegative));
    return v && isNegative ? std::optional(-*v) : v;
}

std::optional<std::int64_t> parseSize(std::string_view s) {
    int shift = 0;
    if (s.ends_with('K')) shift = 10;
    else if (s.ends_with('M')) shift = 20;
    else if (s.ends_with('G')) shift = 30;
    if (shift) s.remove_suffix(1);
    const auto v = parseCount(s);
    if (!v || *v > INT64_MAX >> shift) return std::nullopt;
    return *v << shift;
}

std::int64_t countArgument(std::string_view s) {
    const auto v = parseCount(s);
    if (!v) usage("invalid number: ", s);
    return *v;
}

std::int64_t positiveArgument(std::string_view s) {
    const std::int64_t v = countArgument(s);
    if (v == 0) usage("invalid number: ", s);
    return v;
}

char byteArgument(std::string_view s) {
    if (s.size() != 1) usage("invalid argument: ", s);
    return s[0];
}

std::string toBase(std::uint64_t v, int base, std::size_t width) {
    std::array<char, 64> digits;
    const std::string_view text(digits.data(), std::to_chars(digits.data(), digits.data() + digits.size(), v, base).ptr);
    std::string padded(width > text.size() ? width - text.size() : 0, '0');
    return padded += text;
}

}  // namespace toolb
