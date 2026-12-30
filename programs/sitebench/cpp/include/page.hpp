// Pages: the front matter, the blocks with their texts, and the facts that other pages and the global outputs need.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <variant>
#include <vector>

#include "arena.hpp"

namespace siteb {

struct Template;
class Templates;

// ---------------------------------------------------------------- inside of paragraphs and headings

struct Inline {
    enum class Kind { Text, Code, Emphasis, Strong, Link, PageLink };
    Kind kind = Kind::Text;
    std::string_view text{};       // Of links, where they go as the page has it.
    std::size_t position = 0;      // Of links, where in the text their `[` is.
    std::vector<Inline> children{};  // Of emphasis, strong text and links.
    std::string_view href{};         // Of links, once resolved.
    std::string_view label{};        // Of page links, the path of the page whose title is shown, once resolved.

    bool isLink() const { return kind == Kind::Link || kind == Kind::PageLink; }
};

/// The text of a heading or a paragraph: the trimmed lines, with LF in between.
struct InlineText {
    struct Segment {
        std::size_t start;   // Where the line starts in the text,
        std::size_t offset;  // and in the file.
    };
    std::string_view text;
    std::vector<Segment> segments;
    std::vector<Inline> nodes;

    std::size_t offsetOf(std::size_t position) const;
};

/// Parses the text into nodes (m2 section 5).
void parseInlines(InlineText& text, Arena& arena);
/// The text without markup.
void appendPlainText(std::string& out, const std::vector<Inline>& nodes);
/// The text whose words count for the search.
void appendSearchText(std::string& out, const std::vector<Inline>& nodes);

// ---------------------------------------------------------------- blocks

struct Block;
using Blocks = std::vector<Block>;

struct Heading {
    int level;
    InlineText content;
    std::string_view slug;  // Unique in the page.
};
struct Paragraph {
    InlineText content;
};
struct CodeBlock {
    std::string_view language;
    std::vector<std::string_view> lines;
};
struct Quote {
    Blocks blocks;
};
struct List {
    bool isOrdered;
    unsigned long start;
    std::vector<Blocks> items;
};
struct Block {
    std::variant<Heading, Paragraph, CodeBlock, Quote, List> content;
};

// ---------------------------------------------------------------- pages

/// A link that has to lead somewhere.
struct LinkRef {
    std::size_t offset;  // Of the `[` in the file.
    bool isPageLink;     // `[[target]]`, not `[label](target)`.
    std::string_view target;
    Inline* node;        // None if the facts come from the cache.
};

struct TermCount {
    std::string_view term;
    std::size_t count;
};

/// A page's HTML without the titles that its page links show (m3 section 3).
struct Body {
    struct Slot {
        std::size_t at;           // Here belongs
        std::string_view target;  // the title of this page.
    };
    std::string_view html;
    std::vector<Slot> slots;
};

struct Page {
    Arena arena;
    std::string path;    // Relative to SRC.
    std::string source;  // Empty if the facts come from the cache.
    std::uint64_t hash = 0;

    // Front matter.
    std::string_view title;
    long weight = 0;
    std::vector<std::string_view> tags;
    bool isDraft = false;
    std::string_view templateName = "page";
    std::optional<std::size_t> templateOffset;  // Of the `template:` line.
    const Template* layout = nullptr;

    Blocks blocks;

    // Facts.
    std::string url;                               // `a/b.html`
    std::unordered_set<std::string_view> anchors;  // All slugs.
    std::vector<LinkRef> links;                    // As in the file.
    std::vector<TermCount> terms;                  // Not of drafts.
    std::string_view tocHtml;

    // What incremental builds need (m3).
    bool isParsed = false;        // In this build. Otherwise, the facts come from the cache.
    bool hasNewTitle = false;     // Published before and now, with different titles.
    std::optional<Body> body;     // Of published pages, once rendered.
    std::optional<std::uint64_t> outputHash;  // Of what was last written.

    explicit Page(std::string pagePath);

    std::size_t depth() const { return static_cast<std::size_t>(std::ranges::count(url, '/')); }
};

/// Reads the front matter and the rest of `page.source`, and finds the facts. Throws `Failure`.
void parsePage(Page& page, const Templates& templates);
/// Parses the lines after the front matter (m2 section 4).
void parseBlocks(Page& page, std::vector<std::string_view> lines);
/// Slugs, anchors, table of contents, links and terms.
void findFacts(Page& page);

}  // namespace siteb
