// The regular expressions of `sed`: bytes, `.`, sets, `^`, `$`, `\( \)`, `\1` to `\9` and `*`. Matches are searched with
// backtracking, the longest repetition first.
#pragma once

#include <bitset>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace toolb {

class Regex {
public:
    static constexpr std::size_t None = static_cast<std::size_t>(-1);
    struct Span {
        std::size_t begin = None, end = None;
    };
    /// The whole match, then the groups.
    using Match = std::vector<Span>;

    /// A backslash before `delimiter` stands for just that. Nothing if the expression is wrong.
    static std::optional<Regex> parse(std::string_view pattern, char delimiter);

    std::size_t groups() const { return groups_; }
    /// The leftmost match that starts at `from` or later. Whether there is one.
    bool search(std::string_view text, std::size_t from, Match& match) const;

private:
    enum class Kind { Set, Begin, End, Open, Close, Reference };
    struct Node {
        Kind kind = Kind::Set;
        bool isRepeated = false;
        std::size_t group = 0;    // Of those with groups.
        std::bitset<256> set{};   // The bytes that match.
    };
    class Parser;
    class Matcher;

    std::vector<Node> nodes_;
    std::size_t groups_ = 0;
};

}  // namespace toolb
