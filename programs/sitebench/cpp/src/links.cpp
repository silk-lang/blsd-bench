#include <algorithm>

#include "failure.hpp"
#include "site.hpp"
#include "text.hpp"

namespace siteb {
namespace {

/// How to get from one page to another.
std::string relativeUrl(std::string_view from, std::string_view to) {
    for (;;) {
        const std::size_t end = from.find('/');
        if (end == from.npos || to.substr(0, end + 1) != from.substr(0, end + 1)) break;
        from.remove_prefix(end + 1);
        to.remove_prefix(end + 1);
    }
    std::string url;
    for (auto up = std::ranges::count(from, '/'); up > 0; up--) url += "../";
    return url += to;
}

class Resolver {
public:
    Resolver(Page& page, const PageMap& published) : page_(page), published_(published) {}

    /// True if the link leads into the site.
    bool resolve(const LinkRef& link) {
        const std::string_view target = link.target;
        if (!link.isPageLink) {
            if (target.find("://") != target.npos || target.starts_with("mailto:")) return keep(link, false);
            if (target.starts_with('#')) {
                if (!page_.anchors.contains(target.substr(1))) throw fail(category::BrokenAnchor, link);
                return keep(link, true);
            }
        }
        const std::size_t hash = std::min(target.find('#'), target.size());
        const std::string_view path = target.substr(0, hash), anchor = target.substr(hash);
        if (!path.ends_with(".md")) {
            if (link.isPageLink) throw fail(category::BrokenLink, link);
            return keep(link, false);
        }
        const Page* other = findPage(path);
        if (!other) throw fail(category::BrokenLink, link);
        if (!anchor.empty() && !other->anchors.contains(anchor.substr(1))) throw fail(category::BrokenAnchor, link);
        if (link.node) {
            link.node->href = page_.arena.copy(relativeUrl(page_.url, other->url).append(anchor));
            if (link.isPageLink) link.node->label = other->path;
        }
        return true;
    }

private:
    static bool keep(const LinkRef& link, bool isInside) {
        if (link.node) link.node->href = link.target;
        return isInside;
    }

    /// The page at a path like `../a.md`, seen from this one.
    const Page* findPage(std::string_view path) {
        folders_.clear();
        if (!path.starts_with('/')) {
            forEachPart(page_.url, '/', [&](std::string_view part) { folders_.push_back(part); });
            folders_.pop_back();  // The file.
        }
        bool isInside = true;
        forEachPart(path, '/', [&](std::string_view part) {
            if (part.empty() || part == "." || !isInside) return;
            if (part != "..") folders_.push_back(part);
            else if (folders_.empty()) isInside = false;
            else folders_.pop_back();
        });
        if (!isInside) return nullptr;
        full_ = "content";
        for (std::string_view part : folders_) (full_ += '/') += part;
        const auto found = published_.find(full_);
        return found == published_.end() ? nullptr : found->second;
    }

    Failure fail(std::string_view category, const LinkRef& link) const { return {category, page_.path, link.offset}; }

    Page& page_;
    const PageMap& published_;
    std::vector<std::string_view> folders_;
    std::string full_;
};

}  // namespace

std::uint64_t resolveLinks(Page& page, const PageMap& published) {
    Resolver resolver(page, published);
    std::uint64_t count = 0;
    for (const LinkRef& link : page.links)
        if (resolver.resolve(link)) count++;
    return count;
}

}  // namespace siteb
