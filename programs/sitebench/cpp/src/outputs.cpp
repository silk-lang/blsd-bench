#include <algorithm>
#include <numeric>
#include <tuple>

#include "html.hpp"
#include "site.hpp"
#include "text.hpp"

namespace siteb {

std::string renderNav(const Config& config, const Template& nav, std::span<Page* const> pages) {
    std::vector<const Page*> sorted(pages.begin(), pages.end());
    std::ranges::sort(sorted, [](const Page* a, const Page* b) { return std::tie(a->weight, a->url) < std::tie(b->weight, b->url); });
    std::vector<NavItem> items;
    items.reserve(sorted.size());
    for (const Page* p : sorted) items.push_back({p->title, p->url, std::to_string(p->depth()), std::to_string(p->weight), p->tags});
    std::string out;
    nav.render(out, navScope({config.title, config.baseUrl, items}));
    return out;
}

std::string renderSitemap(const Config& config, std::span<Page* const> pages) {
    std::string out =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<urlset xmlns=\"http://www.sitemaps.org/schemas/sitemap/0.9\">\n";
    for (const Page* p : pages) {
        out += "<url><loc>";
        escapeXml(out, config.baseUrl);
        escapeXml(out, p->url);
        out += "</loc></url>\n";
    }
    return out + "</urlset>\n";
}

SearchIndex renderSearch(std::span<Page* const> pages, const Vocabulary& vocabulary) {
    struct Posting {
        std::size_t page, count;
    };
    // Where the postings of each word start, and where those of the last one end.
    std::vector<std::size_t> starts(vocabulary.size() + 1);
    for (const Page* p : pages)
        for (const TermCount& t : p->terms) starts[t.word + 1]++;
    std::partial_sum(starts.begin(), starts.end(), starts.begin());
    std::vector<Posting> postings(starts.back());
    std::vector<std::size_t> next = starts;
    for (std::size_t i = 0; i < pages.size(); i++)
        for (const TermCount& t : pages[i]->terms) postings[next[t.word]++] = {i, t.count};
    std::vector<std::size_t> words;
    for (std::size_t w = 0; w < vocabulary.size(); w++)
        if (starts[w] != starts[w + 1]) words.push_back(w);
    std::ranges::sort(words, {}, [&](std::size_t w) { return vocabulary[w]; });

    std::string out = "{\"pages\":[\n";
    std::string_view separator;
    for (const Page* p : pages) {
        out += separator;
        separator = ",\n";
        out += "{\"url\":";
        appendJson(out, p->url);
        out += ",\"title\":";
        appendJson(out, p->title);
        out += '}';
    }
    out += "\n],\"terms\":[\n";
    separator = {};
    for (std::size_t w : words) {
        out += separator;
        separator = ",\n";
        out += '[';
        appendJson(out, vocabulary[w]);
        out += ",[";
        for (std::size_t i = starts[w]; i < starts[w + 1]; i++) {
            if (i != starts[w]) out += ',';
            out += '[';
            appendNumber(out, postings[i].page);
            out += ',';
            appendNumber(out, postings[i].count);
            out += ']';
        }
        out += "]]";
    }
    out += "\n]}\n";
    return {std::move(out), words.size()};
}

}  // namespace siteb
