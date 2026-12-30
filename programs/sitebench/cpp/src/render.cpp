#include "html.hpp"

namespace siteb {
namespace {

class Renderer {
public:
    Renderer(std::string& out, std::vector<Body::Slot>& slots) : out_(out), slots_(slots) {}

    void operator()(const Heading& h) {
        const char level = static_cast<char>('0' + h.level);
        out_ += "<h";
        out_ += level;
        out_ += " id=\"";
        out_ += h.slug;
        out_ += "\">";
        inlines(h.content.nodes);
        out_ += "</h";
        out_ += level;
        out_ += '>';
    }

    void operator()(const Paragraph& p) { wrapped("<p>", p.content.nodes, "</p>"); }

    void operator()(const CodeBlock& c) {
        out_ += "<pre><code";
        if (!c.language.empty()) {
            out_ += " class=\"language-";
            escapeHtml(out_, c.language);
            out_ += '"';
        }
        out_ += '>';
        for (std::string_view line : c.lines) {
            escapeHtml(out_, line);
            out_ += '\n';
        }
        out_ += "</code></pre>";
    }

    void operator()(const Quote& q) {
        if (q.blocks.empty()) {
            out_ += "<blockquote></blockquote>";
            return;
        }
        out_ += "<blockquote>\n";
        blocks(q.blocks);
        out_ += "\n</blockquote>";
    }

    void operator()(const List& list) {
        if (!list.isOrdered) out_ += "<ul>";
        else if (list.start == 1) out_ += "<ol>";
        else out_ += "<ol start=\"" + std::to_string(list.start) + "\">";
        for (const Blocks& item : list.items) {
            out_ += "\n<li>";
            for (const Block& b : item) {
                const auto* paragraph = std::get_if<Paragraph>(&b.content);
                if (&b != &item.front()) out_ += '\n';
                else if (paragraph) {
                    inlines(paragraph->content.nodes);
                    continue;
                }
                std::visit(*this, b.content);
            }
            out_ += "</li>";
        }
        out_ += list.isOrdered ? "\n</ol>" : "\n</ul>";
    }

    void blocks(const Blocks& all) {
        for (const Block& b : all) {
            if (&b != &all.front()) out_ += '\n';
            std::visit(*this, b.content);
        }
    }

private:
    void wrapped(std::string_view open, const std::vector<Inline>& nodes, std::string_view close) {
        out_ += open;
        inlines(nodes);
        out_ += close;
    }

    void inlines(const std::vector<Inline>& nodes) {
        for (const Inline& n : nodes) {
            switch (n.kind) {
            case Inline::Kind::Text: escapeHtml(out_, n.text); break;
            case Inline::Kind::Code:
                out_ += "<code>";
                escapeHtml(out_, n.text);
                out_ += "</code>";
                break;
            case Inline::Kind::Emphasis: wrapped("<em>", n.children, "</em>"); break;
            case Inline::Kind::Strong: wrapped("<strong>", n.children, "</strong>"); break;
            case Inline::Kind::Link:
            case Inline::Kind::PageLink:
                out_ += "<a href=\"";
                escapeHtml(out_, n.href);
                out_ += "\">";
                if (n.kind == Inline::Kind::PageLink) slots_.push_back({out_.size(), n.label});
                else inlines(n.children);
                out_ += "</a>";
                break;
            }
        }
    }

    std::string& out_;
    std::vector<Body::Slot>& slots_;
};

}  // namespace

void renderBlocks(std::string& out, std::vector<Body::Slot>& slots, const Blocks& blocks) { Renderer(out, slots).blocks(blocks); }

std::string renderToc(const std::vector<TocEntry>& entries) {
    if (entries.empty()) return {};
    std::string out = "<ul class=\"toc\">\n";
    for (const TocEntry& e : entries) {
        out += "<li class=\"toc-";
        out += static_cast<char>('0' + e.level);
        out += "\"><a href=\"#";
        out += e.slug;
        out += "\">";
        escapeHtml(out, e.text);
        out += "</a></li>\n";
    }
    return out + "</ul>";
}

}  // namespace siteb
