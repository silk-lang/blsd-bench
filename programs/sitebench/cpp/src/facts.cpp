#include <algorithm>
#include <unordered_map>

#include "html.hpp"
#include "page.hpp"
#include "text.hpp"

namespace siteb {
namespace {

constexpr bool isWordByte(char c) { return isLower(c) || isUpper(c) || isDigit(c) || static_cast<unsigned char>(c) >= 0x80; }

class FactFinder {
public:
    explicit FactFinder(Page& page) : page_(page) {}

    void run() {
        walk(page_.blocks);
        std::ranges::sort(page_.links, {}, &LinkRef::offset);
        page_.terms.reserve(terms_.size());
        for (const auto& [term, count] : terms_) page_.terms.push_back({term, count});
        page_.tocHtml = page_.arena.copy(renderToc(toc_));
    }

    void operator()(Heading& h) {
        text_.clear();
        appendPlainText(text_, h.content.nodes);
        h.slug = uniqueSlug(text_);
        if (h.level == 2 || h.level == 3) toc_.push_back({h.level, h.slug, text_});
        addText(h.content);
    }
    void operator()(Paragraph& p) { addText(p.content); }
    void operator()(CodeBlock&) {}
    void operator()(Quote& q) { walk(q.blocks); }
    void operator()(List& list) {
        for (Blocks& item : list.items) walk(item);
    }

private:
    void walk(Blocks& blocks) {
        for (Block& b : blocks) std::visit(*this, b.content);
    }

    std::string_view uniqueSlug(std::string_view text) {
        const std::string base = slugOf(text);
        std::string slug = base;
        for (unsigned long k = 2; page_.anchors.contains(slug); k++) slug = base + "-" + std::to_string(k);
        return *page_.anchors.insert(page_.arena.copy(slug)).first;
    }

    void addText(InlineText& text) {
        addLinks(text, text.nodes);
        if (!page_.isDraft) addTerms(text);
    }

    void addLinks(const InlineText& text, std::vector<Inline>& nodes) {
        for (Inline& n : nodes) {
            if (n.isLink()) page_.links.push_back({text.offsetOf(n.position), n.kind == Inline::Kind::PageLink, n.text, &n});
            addLinks(text, n.children);
        }
    }

    void addTerms(const InlineText& text) {
        text_.clear();
        appendSearchText(text_, text.nodes);
        for (char& c : text_)
            if (isUpper(c)) c = static_cast<char>(c + ('a' - 'A'));
        for (auto from = text_.begin(); from != text_.end();) {
            from = std::find_if(from, text_.end(), isWordByte);
            const auto to = std::find_if_not(from, text_.end(), isWordByte);
            if (to - from >= 2) addTerm({from, to});
            from = to;
        }
    }

    void addTerm(std::string_view word) {
        const auto found = terms_.find(word);
        if (found != terms_.end()) found->second++;
        else terms_.emplace(page_.arena.copy(word), 1);
    }

    Page& page_;
    std::string text_;
    std::vector<TocEntry> toc_;
    std::unordered_map<std::string_view, std::size_t> terms_;
};

}  // namespace

void findFacts(Page& page) { FactFinder(page).run(); }

}  // namespace siteb
