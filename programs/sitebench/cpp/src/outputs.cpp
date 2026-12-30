#include <algorithm>
#include <tuple>

#include "html.hpp"
#include "site.hpp"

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

SearchIndex renderSearch(std::span<Page* const> pages) {
    struct Posting {
        std::size_t page, count;
    };
    struct Term {
        std::string_view text;
        std::vector<Posting> postings;
    };
    std::vector<Term> terms;
    std::unordered_map<std::string_view, std::size_t> numbers;
    for (std::size_t i = 0; i < pages.size(); i++) {
        for (const auto& [text, count] : pages[i]->terms) {
            const auto [entry, isNew] = numbers.try_emplace(text, terms.size());
            if (isNew) terms.push_back({text, {}});
            terms[entry->second].postings.push_back({i, count});
        }
    }
    std::ranges::sort(terms, {}, &Term::text);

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
    for (const Term& t : terms) {
        out += separator;
        separator = ",\n";
        out += '[';
        appendJson(out, t.text);
        out += ",[";
        for (const Posting& p : t.postings) {
            if (&p != &t.postings.front()) out += ',';
            ((((out += '[') += std::to_string(p.page)) += ',') += std::to_string(p.count)) += ']';
        }
        out += "]]";
    }
    out += "\n]}\n";
    return {std::move(out), terms.size()};
}

}  // namespace siteb
