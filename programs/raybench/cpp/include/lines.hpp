// The rules for lines and words that scenes and OBJ files share (spec m1.2 "Scene file", spec m2.1 "OBJ subset").
#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "files.hpp"

namespace rayb {

class LineReader {
public:
    LineReader(std::string path, std::string_view text);

    /// Goes to the next line that is neither blank nor a comment. False at the end.
    bool next();

    std::string_view keyword() const { return words_[0]; }
    std::span<const std::string_view> args() const { return std::span(words_).subspan(1); }

    /// An error in this line.
    Failure failure(std::string_view what) const { return parseFailure(path_, number_, what); }
    /// Throws unless the keyword has this many arguments.
    void expectArgs(std::size_t count) const;

    /// The numbers from an argument on.
    template <std::size_t N>
    std::array<double, N> numbers(std::size_t from = 0) const {
        std::array<double, N> all;
        for (std::size_t i = 0; i < N; i++) all[i] = number(args()[from + i]);
        return all;
    }

private:
    double number(std::string_view word) const;
    void split(std::string_view line);

    std::string path_;
    std::string_view rest_;
    std::vector<std::string_view> words_;
    long number_ = 0;
};

/// -?[0-9]+(\.[0-9]+)? with at most 15 digits, 9 of them after the point, up to a million.
std::optional<double> parseNumber(std::string_view word);
/// -?[0-9]{1,10} from `lo` to `hi`.
std::optional<int> parseInt(std::string_view word, int lo, int hi);

constexpr bool isDigit(char c) { return c >= '0' && c <= '9'; }

}  // namespace rayb
