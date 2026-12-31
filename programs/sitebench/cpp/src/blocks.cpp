#include <algorithm>
#include <span>

#include "failure.hpp"
#include "page.hpp"
#include "text.hpp"

namespace siteb {
namespace {

constexpr int MaxDepth = 8;

/// The lines of a page, or what is left of them inside of quotes and lists. All are parts of the source.
using Lines = std::span<const std::string_view>;

std::size_t countLeading(std::string_view s, char c) { return std::min(s.find_first_not_of(c), s.size()); }

std::string_view skip(std::string_view s, std::size_t n) { return s.substr(std::min(n, s.size())); }

/// How many backticks open a code block, or zero.
std::size_t fenceOf(std::string_view line) {
    const std::size_t n = countLeading(line, '`');
    return n >= 3 ? n : 0;
}

/// Zero if the line is no heading.
int headingLevel(std::string_view line) {
    const std::size_t n = countLeading(line, '#');
    return n >= 1 && n <= 6 && (n == line.size() || isSpace(line[n])) ? static_cast<int>(n) : 0;
}

struct Marker {
    std::size_t indent;
    bool isOrdered;
    unsigned long number;
    std::size_t content;  // The column where the item's text starts.
};

std::optional<Marker> listMarker(std::string_view line) {
    const std::size_t indent = countLeading(line, ' ');
    const std::string_view rest = line.substr(indent);
    if (rest.empty()) return std::nullopt;
    Marker m{indent, false, 0, 0};
    std::size_t length = 1;
    if (rest[0] != '-' && rest[0] != '*') {
        std::size_t digits = 0;
        for (; digits < rest.size() && digits < 9 && isDigit(rest[digits]); digits++) m.number = m.number * 10 + static_cast<unsigned long>(rest[digits] - '0');
        if (digits == 0 || digits == rest.size() || rest[digits] != '.') return std::nullopt;
        length = digits + 1;
        m.isOrdered = true;
    }
    if (rest.size() > length && rest[length] != ' ') return std::nullopt;
    m.content = indent + length + 1;
    return m;
}

bool startsBlock(std::string_view line) { return fenceOf(line) || headingLevel(line) || line.starts_with('>') || listMarker(line); }

class BlockParser {
public:
    explicit BlockParser(Page& page) : page_(page), source_(page.source) {}

    Blocks parse(Lines lines, int depth) {
        Blocks blocks;
        for (std::size_t i = 0; i < lines.size();) {
            const std::string_view line = lines[i];
            const Lines rest = lines.subspan(i);
            if (isBlank(line)) i++;
            else if (fenceOf(line)) i += code(blocks, rest);
            else if (const int level = headingLevel(line)) i += heading(blocks, line, level);
            else if (line[0] == '>') i += quote(blocks, rest, depth);
            else if (listMarker(line)) i += list(blocks, rest, depth);
            else i += paragraph(blocks, rest);
        }
        return blocks;
    }

private:
    // Each of these adds a block that starts in the first line, and returns how many lines it has.

    std::size_t code(Blocks& blocks, Lines lines) const {
        const std::size_t fence = fenceOf(lines[0]);
        const auto closes = [&](std::string_view line) {
            while (!line.empty() && isSpace(line.back())) line.remove_suffix(1);
            return line.size() >= fence && countLeading(line, '`') == line.size();
        };
        const auto end = std::find_if(lines.begin() + 1, lines.end(), closes);
        if (end == lines.end()) throw fail(category::UnclosedFence, lines[0]);
        constexpr std::string_view Whitespace = " \t\n\r\v\f";
        std::string_view language = lines[0].substr(fence);
        language = skip(language, language.find_first_not_of(Whitespace));
        language = language.substr(0, language.find_first_of(Whitespace));
        blocks.push_back({CodeBlock{language, {lines.begin() + 1, end}}});
        return static_cast<std::size_t>(end - lines.begin()) + 1;
    }

    std::size_t heading(Blocks& blocks, std::string_view line, int level) {
        const std::string_view text = trim(line.substr(static_cast<std::size_t>(level)));
        Heading h{level, {text, {{0, offsetIn(source_, text)}}, {}}, {}};
        parseInlines(h.content, tokens_);
        blocks.push_back({std::move(h)});
        return 1;
    }

    std::size_t quote(Blocks& blocks, Lines lines, int depth) {
        checkDepth(depth, lines[0]);
        std::vector<std::string_view> inner;
        for (std::string_view line : lines) {
            if (!line.starts_with('>')) break;
            inner.push_back(line.substr(line.starts_with("> ") ? 2 : 1));
        }
        blocks.push_back({Quote{parse(inner, depth + 1)}});
        return inner.size();
    }

    std::size_t list(Blocks& blocks, Lines lines, int depth) {
        checkDepth(depth, lines[0]);
        const auto skipBlank = [&](std::size_t i) {
            while (i < lines.size() && isBlank(lines[i])) i++;
            return i;
        };
        const Marker first = *listMarker(lines[0]);
        List list{first.isOrdered, first.number, {}};
        std::vector<std::string_view> inner;
        std::size_t i = 0;
        for (;;) {
            const std::size_t column = listMarker(lines[i])->content;
            const auto isInside = [&](std::size_t k) { return k < lines.size() && countLeading(lines[k], ' ') >= column; };
            inner.assign(1, skip(lines[i], column));
            i++;
            for (;;) {
                // Blank lines belong to the item only if more of it follows.
                const std::size_t next = skipBlank(i);
                if (!isInside(next)) break;
                for (; i <= next; i++) inner.push_back(skip(lines[i], column));
            }
            list.items.push_back(parse(inner, depth + 1));
            const std::size_t next = skipBlank(i);
            const auto marker = next < lines.size() ? listMarker(lines[next]) : std::nullopt;
            if (!marker || marker->indent != first.indent || marker->isOrdered != first.isOrdered) break;
            i = next;
        }
        blocks.push_back({std::move(list)});
        return i;
    }

    std::size_t paragraph(Blocks& blocks, Lines lines) {
        Paragraph p;
        text_.clear();
        std::size_t count = 0;
        for (; count < lines.size() && !isBlank(lines[count]) && (count == 0 || !startsBlock(lines[count])); count++) {
            const std::string_view line = trim(lines[count]);
            if (count > 0) text_ += '\n';
            p.content.segments.push_back({text_.size(), offsetIn(source_, line)});
            text_ += line;
        }
        p.content.text = count == 1 ? trim(lines[0]) : page_.arena.copy(text_);
        parseInlines(p.content, tokens_);
        blocks.push_back({std::move(p)});
        return count;
    }

    void checkDepth(int depth, std::string_view line) const {
        if (depth == MaxDepth) throw fail(category::TooDeep, line);
    }
    Failure fail(std::string_view category, std::string_view line) const { return {category, page_.path, offsetIn(source_, line)}; }

    Page& page_;
    std::string_view source_;
    std::string text_;
    InlineTokens tokens_;
};

}  // namespace

void parseBlocks(Page& page, std::span<const std::string_view> lines) { page.blocks = BlockParser(page).parse(lines, 0); }

}  // namespace siteb
