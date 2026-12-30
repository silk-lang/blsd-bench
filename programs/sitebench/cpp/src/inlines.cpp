// Inline syntax (m2 section 5): first the text becomes tokens, then stars that belong together become emphasis.
#include <algorithm>
#include <array>

#include "page.hpp"
#include "text.hpp"

namespace siteb {
namespace {

struct Token {
    enum class Kind { Text, Code, PageLink, Link, Star };
    Kind kind;
    std::string_view text;     // Of links, where they go.
    std::size_t position = 0;  // Of links.
    std::vector<Token> label{};  // Of links.
    // One or two stars.
    std::size_t size = 0;
    bool canOpen = false, canClose = false;
};
using Tokens = std::vector<Token>;

constexpr bool isPunctuation(char c) { return (c >= 33 && c <= 47) || (c >= 58 && c <= 64) || (c >= 91 && c <= 96) || (c >= 123 && c <= 126); }
constexpr bool isWhitespace(char c) { return isSpace(c) || c == '\n'; }

class Tokenizer {
public:
    Tokenizer(std::string_view text, Arena& arena) : text_(text), arena_(arena) {}

    /// The tokens of a part of the text.
    Tokens run(std::size_t start, std::size_t end, bool allowsLinks) {
        Tokens tokens;
        for (std::size_t i = start; i < end;) {
            const char c = text_[i];
            if (c == '\\' && i + 1 < end && isPunctuation(text_[i + 1])) {
                pending_ += text_[i + 1];
                i += 2;
                continue;
            }
            std::size_t used = 0;
            if (c == '`') used = code(tokens, i, end);
            else if (c == '*') used = stars(tokens, i, start, end);
            else if (c == '[' && allowsLinks) used = link(tokens, i, end);
            if (used == 0) {
                pending_ += c;
                used = 1;
            }
            i += used;
        }
        flush(tokens);
        return tokens;
    }

private:
    /// How many times the byte at `i` repeats.
    std::size_t runLength(std::size_t i, std::size_t end) const {
        std::size_t n = 1;
        while (i + n < end && text_[i + n] == text_[i]) n++;
        return n;
    }

    /// The text so far becomes a token.
    void flush(Tokens& tokens) {
        if (pending_.empty()) return;
        tokens.push_back({Token::Kind::Text, arena_.copy(pending_)});
        pending_.clear();
    }

    // Each of these returns how many bytes it used.

    std::size_t code(Tokens& tokens, std::size_t i, std::size_t end) {
        const std::size_t ticks = runLength(i, end), from = i + ticks;
        for (std::size_t j = from; j < end;) {
            if (text_[j] != '`') {
                j++;
                continue;
            }
            const std::size_t n = runLength(j, end);
            if (n == ticks) {
                flush(tokens);
                tokens.push_back({Token::Kind::Code, text_.substr(from, j - from)});
                return j + n - i;
            }
            j += n;
        }
        pending_.append(ticks, '`');
        return ticks;
    }

    std::size_t stars(Tokens& tokens, std::size_t i, std::size_t start, std::size_t end) {
        const std::size_t count = runLength(i, end);
        flush(tokens);
        for (std::size_t p = i; p < i + count;) {
            const std::size_t size = i + count - p >= 2 ? 2 : 1;
            Token star{Token::Kind::Star, size == 2 ? "**" : "*"};
            star.size = size;
            star.canOpen = p + size < end && !isWhitespace(text_[p + size]);
            star.canClose = p > start && !isWhitespace(text_[p - 1]);
            tokens.push_back(std::move(star));
            p += size;
        }
        return count;
    }

    std::size_t link(Tokens& tokens, std::size_t i, std::size_t end) {
        const std::string_view text = text_.substr(0, end);
        if (text.substr(i).starts_with("[[")) {
            const std::size_t close = text.find("]]", i + 2);
            if (close != text.npos) {
                const std::string_view target = text.substr(i + 2, close - i - 2);
                if (!target.empty() && std::ranges::none_of(target, [](char c) { return isWhitespace(c) || c == ']'; })) {
                    flush(tokens);
                    tokens.push_back({Token::Kind::PageLink, target, i});
                    return close + 2 - i;
                }
            }
        }
        const std::size_t labelEnd = findLabelEnd(text, i + 1);
        if (labelEnd == text.npos || !text.substr(labelEnd + 1).starts_with('(')) return 0;
        const std::size_t from = labelEnd + 2, close = text.find(')', from);
        if (close == text.npos) return 0;
        const std::string_view target = text.substr(from, close - from);
        if (target.empty() || std::ranges::any_of(target, [](char c) { return isWhitespace(c) || c == '('; })) return 0;
        flush(tokens);
        Token t{Token::Kind::Link, target, i};
        t.label = run(i + 1, labelEnd, false);
        tokens.push_back(std::move(t));
        return close + 1 - i;
    }

    /// The `]` that ends a label, unless a `[` comes first.
    static std::size_t findLabelEnd(std::string_view text, std::size_t from) {
        for (std::size_t k = from; k < text.size(); k++) {
            if (text[k] == ']') return k;
            if (text[k] == '[') break;
            if (text[k] == '\\' && k + 1 < text.size()) k++;
        }
        return text.npos;
    }

    std::string_view text_;
    Arena& arena_;
    std::string pending_;
};

class TreeBuilder {
public:
    static std::vector<Inline> build(Tokens& tokens) { return TreeBuilder(tokens).range(0, tokens.size()); }

private:
    explicit TreeBuilder(Tokens& tokens) : tokens_(tokens) {
        const std::size_t count = tokens.size();
        for (auto& next : closers_) next.assign(count + 2, count);
        for (std::size_t i = count; i-- > 0;) {
            const Token& t = tokens[i];
            for (std::size_t size : {1u, 2u}) {
                const bool closes = t.kind == Token::Kind::Star && t.canClose && t.size == size;
                closers_[size - 1][i] = closes ? i : closers_[size - 1][i + 1];
            }
        }
    }

    std::vector<Inline> range(std::size_t from, std::size_t to) {
        std::vector<Inline> nodes;
        for (std::size_t i = from; i < to; i++) {
            Token& t = tokens_[i];
            if (t.kind == Token::Kind::Star && t.canOpen && i + 2 <= to) {
                const std::size_t close = closers_[t.size - 1][i + 2];
                if (close < to) {
                    nodes.push_back({.kind = t.size == 2 ? Inline::Kind::Strong : Inline::Kind::Emphasis, .children = range(i + 1, close)});
                    i = close;
                    continue;
                }
            }
            Inline node{.kind = kindOf(t.kind), .text = t.text, .position = t.position};
            if (t.kind == Token::Kind::Link) node.children = build(t.label);
            nodes.push_back(std::move(node));
        }
        return nodes;
    }

    static Inline::Kind kindOf(Token::Kind kind) {
        switch (kind) {
        case Token::Kind::Code: return Inline::Kind::Code;
        case Token::Kind::PageLink: return Inline::Kind::PageLink;
        case Token::Kind::Link: return Inline::Kind::Link;
        case Token::Kind::Text:
        case Token::Kind::Star: break;
        }
        return Inline::Kind::Text;
    }

    Tokens& tokens_;
    /// From each token on, the next one or two stars that can close.
    std::array<std::vector<std::size_t>, 2> closers_;
};

}  // namespace

void parseInlines(InlineText& text, Arena& arena) {
    Tokens tokens = Tokenizer(text.text, arena).run(0, text.text.size(), true);
    text.nodes = TreeBuilder::build(tokens);
}

std::size_t InlineText::offsetOf(std::size_t position) const {
    const Segment& s = *(std::ranges::upper_bound(segments, position, {}, &Segment::start) - 1);
    return s.offset + (position - s.start);
}

void appendPlainText(std::string& out, const std::vector<Inline>& nodes) {
    for (const Inline& n : nodes) {
        if (n.kind == Inline::Kind::Text || n.kind == Inline::Kind::Code || n.kind == Inline::Kind::PageLink) out += n.text;
        else appendPlainText(out, n.children);
    }
}

void appendSearchText(std::string& out, const std::vector<Inline>& nodes) {
    for (const Inline& n : nodes) {
        if (n.kind == Inline::Kind::Text) out += n.text;
        else if (n.kind == Inline::Kind::Code || n.kind == Inline::Kind::PageLink) out += ' ';
        else appendSearchText(out, n.children);
    }
}

}  // namespace siteb
