#include <algorithm>
#include <array>
#include <span>

#include "failure.hpp"
#include "page.hpp"
#include "templates.hpp"
#include "text.hpp"

namespace siteb {
namespace {

/// `-?[0-9]+` without extra zeros, up to a million.
std::optional<long> parseWeight(std::string_view s) {
    const bool isNegative = s.starts_with('-');
    if (isNegative) s.remove_prefix(1);
    if (s.empty() || s.size() > 7 || !std::ranges::all_of(s, isDigit)) return std::nullopt;
    long n = 0;
    for (char c : s) n = n * 10 + (c - '0');
    if ((s.size() > 1 && s[0] == '0') || (isNegative && n == 0) || n > 1000000) return std::nullopt;
    return isNegative ? -n : n;
}

/// `[a, b]`
std::optional<std::vector<std::string_view>> parseTags(std::string_view s) {
    if (s.size() < 2 || !s.starts_with('[') || !s.ends_with(']')) return std::nullopt;
    s = s.substr(1, s.size() - 2);
    std::vector<std::string_view> tags;
    if (trimSpaces(s).empty()) return tags;
    bool isGood = true;
    forEachPart(s, ',', [&](std::string_view part) {
        const std::string_view tag = trimSpaces(part);
        const bool isTag = !tag.empty() && std::ranges::all_of(tag, [](char c) { return isLower(c) || isDigit(c) || c == '-'; });
        if (!isTag || std::ranges::find(tags, tag) != tags.end()) isGood = false;
        tags.push_back(tag);
    });
    if (!isGood) return std::nullopt;
    return tags;
}

/// Sets what an entry says. False if the value is not allowed.
using Setter = bool (*)(Page&, std::string_view value, std::size_t offset, const Templates&);
struct Key {
    std::string_view name;
    Setter set;
};
constexpr std::array<Key, 5> Keys{{
    {"title", [](Page& page, std::string_view value, std::size_t, const Templates&) {
         page.title = value;
         return !value.empty();
     }},
    {"weight", [](Page& page, std::string_view value, std::size_t, const Templates&) {
         const auto weight = parseWeight(value);
         page.weight = weight.value_or(0);
         return weight.has_value();
     }},
    {"tags", [](Page& page, std::string_view value, std::size_t, const Templates&) {
         auto tags = parseTags(value);
         if (tags) page.tags = std::move(*tags);
         return tags.has_value();
     }},
    {"draft", [](Page& page, std::string_view value, std::size_t, const Templates&) {
         page.isDraft = value == "true";
         return page.isDraft || value == "false";
     }},
    {"template", [](Page& page, std::string_view value, std::size_t offset, const Templates& templates) {
         page.templateName = value;
         page.templateOffset = offset;
         return templates.findForPage(value) != nullptr;
     }},
}};

/// `content/a/b.md` becomes `a/b.html`.
std::string urlOf(std::string_view path) {
    path.remove_prefix(std::string_view("content/").size());
    path.remove_suffix(std::string_view(".md").size());
    return std::string(path) + ".html";
}

}  // namespace

Page::Page(std::string pagePath) : path(std::move(pagePath)), url(urlOf(path)) {}

void parsePage(Page& page, const Templates& templates) {
    const std::string_view source = page.source;
    std::vector<std::string_view> lines = splitLines(source);
    const auto fail = [&](std::string_view category, std::size_t offset) { return Failure{category, page.path, offset}; };
    if (lines.empty() || lines[0] != "---") throw fail(category::FrontMatter, 0);
    std::array<bool, Keys.size()> seen{};
    std::size_t next = 1;
    for (;; next++) {
        if (next == lines.size()) throw fail(category::FrontMatter, source.size());
        const std::string_view line = lines[next];
        const std::size_t offset = offsetIn(source, line);
        if (line == "---") {
            if (!seen[0]) throw fail(category::MissingTitle, offset);
            break;
        }
        if (isBlank(line)) continue;
        const auto entry = parseEntry(line);
        const auto key = entry ? std::ranges::find(Keys, entry->key, &Key::name) : Keys.end();
        if (key == Keys.end()) throw fail(category::FrontMatter, offset);
        bool& isSeen = seen[static_cast<std::size_t>(key - Keys.begin())];
        if (isSeen) throw fail(category::FrontMatter, offset);
        if (!key->set(page, entry->value, offset, templates)) throw fail(category::BadValue, offset);
        isSeen = true;
    }
    page.layout = templates.find(page.templateName);
    lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(next) + 1);
    parseBlocks(page, std::move(lines));
    findFacts(page);
}

}  // namespace siteb
