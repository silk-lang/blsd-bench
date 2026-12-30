#include "regex.hpp"

#include <array>
#include <utility>

namespace toolb {
namespace {

struct BadPattern {};

constexpr std::size_t byteOf(char c) { return static_cast<unsigned char>(c); }

}  // namespace

class Regex::Parser {
public:
    Parser(std::string_view pattern, char delimiter) : pattern_(pattern), delimiter_(delimiter) {}

    Regex run() {
        if (pattern_.empty()) throw BadPattern{};
        while (at_ < pattern_.size()) {
            const char c = pattern_[at_++];
            if (c == '^' && at_ == 1) add(Kind::Begin);
            else if (c == '$' && at_ == pattern_.size()) add(Kind::End);
            else if (c == '*') repeat();
            else if (c == '\\') escape(next());
            else if (c == '[') addSet();
            else if (c == '.') add(Kind::Set).set.set();
            else addByte(c);
        }
        if (!open_.empty()) throw BadPattern{};
        return std::move(regex_);
    }

private:
    char next() {
        if (at_ == pattern_.size()) throw BadPattern{};
        return pattern_[at_++];
    }

    Node& add(Kind kind, std::size_t group = 0) { return regex_.nodes_.emplace_back(Node{.kind = kind, .group = group}); }
    void addByte(char c) { add(Kind::Set).set.set(byteOf(c)); }

    void repeat() {
        Node* last = regex_.nodes_.empty() ? nullptr : &regex_.nodes_.back();
        if (last && last->kind == Kind::Close) throw BadPattern{};
        if (last && !last->isRepeated && (last->kind == Kind::Set || last->kind == Kind::Reference)) last->isRepeated = true;
        else addByte('*');
    }

    void escape(char c) {
        if (c == delimiter_) {
            addByte(c);
        } else if (c == '(') {
            open_.push_back(++regex_.groups_);
            add(Kind::Open, regex_.groups_);
        } else if (c == ')') {
            if (open_.empty()) throw BadPattern{};
            const std::size_t group = open_.back();
            open_.pop_back();
            if (group < isClosed_.size()) isClosed_[group] = true;
            add(Kind::Close, group);
        } else if (c >= '1' && c <= '9') {
            const auto group = static_cast<std::size_t>(c - '0');
            if (!isClosed_[group]) throw BadPattern{};
            add(Kind::Reference, group);
        } else if (std::string_view(".*[]\\^$/").find(c) != std::string_view::npos) {
            addByte(c);
        } else {
            throw BadPattern{};
        }
    }

    /// A byte in a set. The delimiter may have a backslash there.
    std::size_t setByte() {
        const char c = next();
        if (c == '\\' && at_ < pattern_.size() && pattern_[at_] == delimiter_) return byteOf(next());
        return byteOf(c);
    }

    void addSet() {
        const bool isNegated = pattern_.substr(at_).starts_with('^');
        at_ += isNegated;
        std::bitset<256> set;
        for (bool isFirst = true; isFirst || !pattern_.substr(at_).starts_with(']'); isFirst = false) {
            const std::size_t from = setByte();
            std::size_t to = from;
            const std::string_view rest = pattern_.substr(at_);
            if (rest.size() >= 2 && rest[0] == '-' && rest[1] != ']') {
                at_++;
                to = setByte();
            }
            if (to < from) throw BadPattern{};
            for (std::size_t b = from; b <= to; b++) set.set(b);
        }
        at_++;
        add(Kind::Set).set = isNegated ? ~set : set;
    }

    std::string_view pattern_;
    char delimiter_;
    std::size_t at_ = 0;
    std::vector<std::size_t> open_;
    std::array<bool, 10> isClosed_{};
    Regex regex_;
};

std::optional<Regex> Regex::parse(std::string_view pattern, char delimiter) {
    try {
        return Parser(pattern, delimiter).run();
    } catch (const BadPattern&) {
        return std::nullopt;
    }
}

class Regex::Matcher {
public:
    Matcher(const std::vector<Node>& nodes, std::string_view text, Match& match) : nodes_(nodes), text_(text), match_(match) {}

    /// Matches from node `i` on. Returns where the match ends, or `None`.
    std::size_t run(std::size_t i, std::size_t at) {
        if (i == nodes_.size()) return at;
        const Node& node = nodes_[i];
        switch (node.kind) {
        case Kind::Set: {
            if (!node.isRepeated) return isIn(node, at) ? run(i + 1, at + 1) : None;
            std::size_t end = at;
            while (isIn(node, end)) end++;
            for (;; end--) {
                const std::size_t result = run(i + 1, end);
                if (result != None || end == at) return result;
            }
        }
        case Kind::Begin: return at == 0 ? run(i + 1, at) : None;
        case Kind::End: return at == text_.size() ? run(i + 1, at) : None;
        case Kind::Open: return mark(match_[node.group].begin, i, at);
        case Kind::Close: return mark(match_[node.group].end, i, at);
        case Kind::Reference: break;
        }
        const Span group = match_[node.group];
        const std::string_view word = group.end > group.begin ? text_.substr(group.begin, group.end - group.begin) : std::string_view();
        if (!node.isRepeated) return text_.substr(at).starts_with(word) ? run(i + 1, at + word.size()) : None;
        if (word.empty()) return run(i + 1, at);
        std::size_t end = at;
        while (text_.substr(end).starts_with(word)) end += word.size();
        for (;; end -= word.size()) {
            const std::size_t result = run(i + 1, end);
            if (result != None || end == at) return result;
        }
    }

private:
    bool isIn(const Node& node, std::size_t at) const { return at < text_.size() && node.set[byteOf(text_[at])]; }

    std::size_t mark(std::size_t& place, std::size_t i, std::size_t at) {
        const std::size_t before = std::exchange(place, at);
        const std::size_t result = run(i + 1, at);
        if (result == None) place = before;
        return result;
    }

    const std::vector<Node>& nodes_;
    std::string_view text_;
    Match& match_;
};

bool Regex::search(std::string_view text, std::size_t from, Match& match) const {
    for (std::size_t begin = from; begin <= text.size(); begin++) {
        match.assign(groups_ + 1, Span{});
        const std::size_t end = Matcher(nodes_, text, match).run(0, begin);
        if (end == None) continue;
        match[0] = {begin, end};
        return true;
    }
    return false;
}

}  // namespace toolb
