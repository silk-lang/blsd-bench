#include "lines.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace rayb {
namespace {

constexpr std::size_t MaxLine = 4096;
constexpr double MaxCoordinate = 1000000.0;
constexpr std::string_view Blanks = " \t";

bool isAllowed(char c) { return (c >= 0x20 && c < 0x7F) || c == '\t'; }

/// Takes the digits from the start.
std::string_view takeDigits(std::string_view& s) {
    const auto n = static_cast<std::size_t>(std::ranges::find_if_not(s, isDigit) - s.begin());
    const std::string_view digits = s.substr(0, n);
    s.remove_prefix(n);
    return digits;
}

bool takeMinus(std::string_view& s) {
    if (!s.starts_with('-')) return false;
    s.remove_prefix(1);
    return true;
}

}  // namespace

LineReader::LineReader(std::string path, std::string_view text) : path_(std::move(path)), rest_(text) {
    if (text.size() > MaxFile) throw failure("file too large");
}

bool LineReader::next() {
    while (!rest_.empty()) {
        const std::size_t end = rest_.find('\n');
        const std::string_view line = rest_.substr(0, end);
        rest_.remove_prefix(end == rest_.npos ? rest_.size() : end + 1);
        number_++;
        if (line.size() > MaxLine) throw failure("line too long");
        if (line.find('\r') != line.npos) throw failure("carriage return");
        const std::size_t first = line.find_first_not_of(Blanks);
        if (first == line.npos || line[first] == '#') continue;
        if (!std::ranges::all_of(line, isAllowed)) throw failure("invalid byte");
        split(line);
        return true;
    }
    return false;
}

void LineReader::split(std::string_view line) {
    words_.clear();
    for (std::size_t from = line.find_first_not_of(Blanks); from != line.npos;) {
        const std::size_t to = std::min(line.find_first_of(Blanks, from), line.size());
        words_.push_back(line.substr(from, to - from));
        from = line.find_first_not_of(Blanks, to);
    }
}

void LineReader::expectArgs(std::size_t count) const {
    if (args().size() != count) throw failure("wrong number of fields");
}

double LineReader::number(std::string_view word) const {
    const auto value = parseNumber(word);
    if (!value) throw failure("bad number");
    return *value;
}

std::optional<double> parseNumber(std::string_view s) {
    static constexpr std::array<double, 10> Powers{1.0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9};
    const bool isNegative = takeMinus(s);
    const std::string_view whole = takeDigits(s);
    std::string_view fraction;
    if (s.starts_with('.')) {
        s.remove_prefix(1);
        fraction = takeDigits(s);
        if (fraction.empty()) return std::nullopt;
    }
    if (whole.empty() || !s.empty() || whole.size() + fraction.size() > 15 || fraction.size() > 9) return std::nullopt;
    std::uint64_t m = 0;
    for (std::string_view digits : {whole, fraction})
        for (char c : digits) m = m * 10 + static_cast<std::uint64_t>(c - '0');
    const double v = static_cast<double>(m) / Powers[fraction.size()];
    if (v > MaxCoordinate) return std::nullopt;
    return isNegative ? -v : v;
}

std::optional<int> parseInt(std::string_view s, int lo, int hi) {
    const bool isNegative = takeMinus(s);
    const std::string_view digits = takeDigits(s);
    if (digits.empty() || digits.size() > 10 || !s.empty()) return std::nullopt;
    std::int64_t v = 0;
    for (char c : digits) v = v * 10 + (c - '0');
    if (isNegative) v = -v;
    if (v < lo || v > hi) return std::nullopt;
    return static_cast<int>(v);
}

}  // namespace rayb
