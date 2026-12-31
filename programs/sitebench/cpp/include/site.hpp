// What belongs to the whole site: site.conf, the links between pages, and the outputs that list all pages.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

#include "page.hpp"
#include "templates.hpp"

namespace siteb {

struct Config {
    std::string source;
    std::string_view title, baseUrl;  // Parts of the source.

    /// Reads the source. Throws `Failure`.
    void parse();
};

/// Published pages by path.
using PageMap = std::unordered_map<std::string_view, Page*>;

/// Resolves the links of a page and returns how many lead into the site. Throws `Failure`.
std::uint64_t resolveLinks(Page& page, const PageMap& published);

std::string renderNav(const Config& config, const Template& nav, std::span<Page* const> pages);

// For these, pages are in the order of their URLs.
std::string renderSitemap(const Config& config, std::span<Page* const> pages);
struct SearchIndex {
    std::string json;
    std::size_t terms;
};
SearchIndex renderSearch(std::span<Page* const> pages, const Vocabulary& vocabulary);

}  // namespace siteb
