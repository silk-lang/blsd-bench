// Inline syntax (m2 section 5): first the text becomes tokens, then stars that belong together become emphasis.
#include <algorithm>
#include <array>

#include "page.hpp"
#include "text.hpp"

namespace siteb {
namespace {

using Tokens = std::vector<InlineToken>;
using Kind = InlineToken::Kind;

constexpr bool isPunctuation(char c) { return (c >= 33 && c <= 47) || (c >= 58 && c <= 64) || (c >= 91 && c <= 96) || (c >= 123 && c <= 126); }
constexpr bool isWhitespace(char c) { return isSpace(c) || c == '\n'; }

/// All tokens are parts of the text.
class Tokenizer {
public:
    Tokenizer(std::string_view text, InlineTokens& tokens) : text_(text), tokens_(tokens) {}

    void run() {
        tokens_.all.clear();
        tokens_.labels.clear();
        run(tokens_.all, 0, text_.size(), true);
    }

private:
    /// Adds the tokens of a part of the text.
    void run(Tokens& tokens, std::size_t start, std::size_t end, bool allowsLinks) {
        plain_ = start;
        for (std::size_t i = start; i < end;) {
            const char c = text_[i];
            if (c == '\\' && i + 1 < end && isPunctuation(text_[i + 1])) {
                flush(tokens, i);
                plain_ = i + 1;
                i += 2;
                continue;
            }
            std::size_t used = 0;
            if (c == '`') used = code(tokens, i, end);
            else if (c == '*') used = stars(tokens, i, start, end);
            else if (c == '[' && allowsLinks) used = link(tokens, i, end);
            i += std::max<std::size_t>(used, 1);
        }
        flush(tokens, end);
    }

    /// How many times the byte at `i` repeats.
    std::size_t runLength(std::size_t i, std::size_t end) const {
        std::size_t n = 1;
        while (i + n < end && text_[i + n] == text_[i]) n++;
        return n;
    }

    /// The plain text up to `end` becomes a token.
    void flush(Tokens& tokens, std::size_t end) const {
        if (plain_ < end) tokens.push_back({Kind::Text, text_.substr(plain_, end - plain_)});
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
                flush(tokens, i);
                tokens.push_back({Kind::Code, text_.substr(from, j - from)});
                plain_ = j + n;
                return plain_ - i;
            }
            j += n;
        }
        return ticks;
    }

    std::size_t stars(Tokens& tokens, std::size_t i, std::size_t start, std::size_t end) {
        const std::size_t count = runLength(i, end);
        flush(tokens, i);
        for (std::size_t p = i; p < i + count;) {
            const std::size_t size = i + count - p >= 2 ? 2 : 1;
            InlineToken star{Kind::Star, text_.substr(p, size)};
            star.size = size;
            star.canOpen = p + size < end && !isWhitespace(text_[p + size]);
            star.canClose = p > start && !isWhitespace(text_[p - 1]);
            tokens.push_back(star);
            p += size;
        }
        plain_ = i + count;
        return count;
    }

    std::size_t link(Tokens& tokens, std::size_t i, std::size_t end) {
        const std::string_view text = text_.substr(0, end);
        if (text.substr(i).starts_with("[[")) {
            const std::size_t from = i + 2;
            if (pageLinkEnd_ < from) pageLinkEnd_ = findFrom(from, end, [](char c) { return isWhitespace(c) || c == ']'; });
            if (pageLinkEnd_ > from && text.substr(pageLinkEnd_).starts_with("]]")) {
                flush(tokens, i);
                tokens.push_back({Kind::PageLink, text.substr(from, pageLinkEnd_ - from), i});
                plain_ = pageLinkEnd_ + 2;
                return plain_ - i;
            }
        }
        const std::size_t labelEnd = findLabelEnd(text, i + 1);
        if (labelEnd == text.npos || !text.substr(labelEnd + 1).starts_with('(')) return 0;
        const std::size_t from = labelEnd + 2;
        if (linkEnd_ < from) linkEnd_ = findFrom(from, end, [](char c) { return isWhitespace(c) || c == '(' || c == ')'; });
        if (linkEnd_ <= from || !text.substr(linkEnd_).starts_with(')')) return 0;
        flush(tokens, i);
        InlineToken t{Kind::Link, text.substr(from, linkEnd_ - from), i};
        t.from = tokens_.labels.size();
        run(tokens_.labels, i + 1, labelEnd, false);
        t.to = tokens_.labels.size();
        tokens.push_back(t);
        plain_ = linkEnd_ + 1;
        return plain_ - i;
    }

    template <typename Test>
    std::size_t findFrom(std::size_t from, std::size_t end, Test test) const {
        while (from < end && !test(text_[from])) from++;
        return from;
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
    InlineTokens& tokens_;
    std::size_t plain_ = 0;  // Where the text starts that is in no token yet.
    // Where the last searches for the end of a target stopped. Kept, because a text can have many brackets with nothing
    // behind them.
    std::size_t pageLinkEnd_ = 0, linkEnd_ = 0;
};

/// Finds for all stars the next ones of the same size that can close, with a token in between.
void findClosers(Tokens& tokens) {
    const std::size_t count = tokens.size();
    std::array<std::size_t, 2> next{count, count};
    for (std::size_t i = count; i-- > 0;) {
        if (i + 2 < count && tokens[i + 2].canClose) next[tokens[i + 2].size - 1] = i + 2;
        if (tokens[i].canOpen) tokens[i].closer = next[tokens[i].size - 1];
    }
}

Inline::Kind kindOf(Kind kind) {
    switch (kind) {
    case Kind::Code: return Inline::Kind::Code;
    case Kind::PageLink: return Inline::Kind::PageLink;
    case Kind::Link: return Inline::Kind::Link;
    case Kind::Text:
    case Kind::Star: break;
    }
    return Inline::Kind::Text;
}

std::vector<Inline> buildNodes(const Tokens& tokens, std::size_t from, std::size_t to, const Tokens& labels) {
    std::vector<Inline> nodes;
    nodes.reserve(to - from);
    for (std::size_t i = from; i < to; i++) {
        const InlineToken& t = tokens[i];
        if (t.canOpen && t.closer < to) {
            nodes.push_back({.kind = t.size == 2 ? Inline::Kind::Strong : Inline::Kind::Emphasis, .children = buildNodes(tokens, i + 1, t.closer, labels)});
            i = t.closer;
            continue;
        }
        Inline& node = nodes.emplace_back(Inline{.kind = kindOf(t.kind), .text = t.text, .position = t.position});
        if (t.kind == Kind::Link) node.children = buildNodes(labels, t.from, t.to, labels);
    }
    return nodes;
}

}  // namespace

void parseInlines(InlineText& text, InlineTokens& tokens) {
    Tokenizer(text.text, tokens).run();
    findClosers(tokens.all);
    findClosers(tokens.labels);
    text.nodes = buildNodes(tokens.all, 0, tokens.all.size(), tokens.labels);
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
