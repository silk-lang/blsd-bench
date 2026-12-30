// HTML, XML and JSON.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "page.hpp"

namespace siteb {

/// Adds text with & < > " escaped.
void escapeHtml(std::string& out, std::string_view s);
/// Escapes ' too.
void escapeXml(std::string& out, std::string_view s);
/// Adds a string in quotes.
void appendJson(std::string& out, std::string_view s);
/// The anchor of a heading with this text (m1 section 3).
std::string slugOf(std::string_view text);

/// Renders blocks with LF in between. The titles that page links show are left out and become slots.
void renderBlocks(std::string& out, std::vector<Body::Slot>& slots, const Blocks& blocks);

struct TocEntry {
    int level;
    std::string_view slug;
    std::string text;
};
/// The table of contents, or nothing if there are no entries.
std::string renderToc(const std::vector<TocEntry>& entries);

}  // namespace siteb
