#include "build.hpp"

#include <algorithm>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "cache.hpp"
#include "failure.hpp"
#include "files.hpp"
#include "html.hpp"
#include "page.hpp"
#include "site.hpp"
#include "templates.hpp"
#include "text.hpp"

namespace siteb {
namespace {

/// Finds the terms whose count is new for some page (m3 section 6).
class TermComparer {
public:
    /// Compares a page's terms. Either side may be missing.
    void compare(const Page* before, const Page* after) {
        counts_.clear();
        if (before)
            for (const auto& [term, count] : before->terms) counts_[term] = count;
        if (after) {
            for (const auto& [term, count] : after->terms) {
                const auto found = counts_.find(term);
                if (found == counts_.end() || found->second != count) changed_.insert(term);
                if (found != counts_.end()) counts_.erase(found);
            }
        }
        for (const auto& [term, count] : counts_) changed_.insert(term);
    }
    std::size_t changed() const { return changed_.size(); }

private:
    std::unordered_map<std::string_view, std::size_t> counts_;
    std::unordered_set<std::string_view> changed_;
};

class Build {
public:
    explicit Build(const Options& options) : options_(options) {}

    void run() {
        checkInputs();
        if (options_.isIncremental) old_ = Cache::load(options_.cache, options_.out);
        stats_.cacheUsed = old_ != nullptr;
        config_.source = readInput("site.conf");
        config_.parse();
        configHash_ = hashOf(config_.source);
        loadTemplates();
        loadPages();
        publish();
        for (Page* p : published_) stats_.linksResolved += resolveLinks(*p, byPath_);
        findChanges();
        renderPages();
        renderGlobalOutputs();
        // Nothing can be wrong with the inputs from here on.
        writeOutputs();
        if (old_) deleteStaleOutputs();
        if (!saveCache(options_.cache, {options_.out, configHash_, templates_, pages_, outputs_})) throw Failure{category::Io, options_.cache};
        stats_.cacheBytes = folderSize(options_.cache);
        if (!options_.stats.empty() && !writeFile(options_.stats, stats_.text())) throw Failure{category::Io, options_.stats};
    }

private:
    // ---------------------------------------------------------------- inputs

    void checkInputs() const {
        for (const char* path : {"site.conf", "content", "templates/page.html", "templates/nav.html"}) {
            const std::string full = options_.src + "/" + path;
            if (!(std::string_view(path) == "content" ? isFolder(full) : isFile(full))) throw Failure{category::MissingInput, path};
        }
    }

    std::string readInput(const std::string& path) {
        auto data = readFile(options_.src + "/" + path);
        if (!data) throw Failure{category::Io, path};
        stats_.filesDiscovered++;
        stats_.bytesRead += data->size();
        return std::move(*data);
    }

    void loadTemplates() {
        constexpr std::string_view Suffix = ".html";
        const auto names = listFiles(options_.src + "/templates", Suffix);
        if (!names) throw Failure{category::Io, "templates"};
        for (const std::string& file : *names) {
            auto t = std::make_unique<Template>();
            t->name = file.substr(0, file.size() - Suffix.size());
            t->path = "templates/" + file;
            if (!isName(t->name)) throw Failure{category::BadPath, t->path};
            t->source = readInput(t->path);
            if (const auto bad = findInvalidUtf8(t->source)) throw Failure{category::BadUtf8, t->path, *bad};
            t->hash = hashOf(t->source);
            t->parse();
            templates_.add(std::move(t));
        }
        templates_.check();
    }

    void loadPages() {
        for (const std::string& path : findPages(options_.src, "content")) {
            checkPagePath(path);
            std::string source = readInput(path);
            const std::uint64_t hash = hashOf(source);
            if (Page* cached = findUnchanged(path, hash)) {
                pages_.push_back(cached);
                continue;
            }
            if (const auto bad = findInvalidUtf8(source)) throw Failure{category::BadUtf8, path, *bad};
            Page& page = *parsed_.emplace_back(std::make_unique<Page>(path));
            page.source = std::move(source);
            page.hash = hash;
            page.isParsed = true;
            parsePage(page, templates_);
            pages_.push_back(&page);
            stats_.pagesParsed++;
        }
    }

    static void checkPagePath(std::string_view path) {
        std::string_view inner = path.substr(std::string_view("content/").size());
        inner.remove_suffix(std::string_view(".md").size());
        forEachPart(inner, '/', [&](std::string_view part) {
            if (!isName(part)) throw Failure{category::BadPath, std::string(path)};
        });
    }

    /// The cached page if its source is the same. Then it has no errors, but its template may be gone.
    Page* findUnchanged(const std::string& path, std::uint64_t hash) const {
        if (!old_) return nullptr;
        const auto found = old_->pageByPath.find(path);
        if (found == old_->pageByPath.end()) return nullptr;
        Page& page = *found->second;
        if (page.hash != hash || !(page.isDraft || (page.body && page.outputHash))) return nullptr;
        if (page.templateOffset && !templates_.findForPage(page.templateName)) throw Failure{category::BadValue, path, *page.templateOffset};
        page.layout = templates_.find(page.templateName);
        return &page;
    }

    void publish() {
        for (Page* p : pages_) {
            if (p->isDraft) continue;
            published_.push_back(p);
            byPath_.emplace(p->path, p);
        }
        for (const Page* p : published_)
            if (p->url == "nav.html" || p->url == "search.json" || p->url == "sitemap.xml") throw Failure{category::OutputCollision, p->path};
    }

    // ---------------------------------------------------------------- rendering (m3 section 5)

    void findChanges() {
        if (old_) {
            for (const auto& t : templates_.all()) {
                const auto found = old_->templates.find(t->name);
                t->isChanged = found == old_->templates.end() || found->second != t->hash;
            }
            for (Page* p : published_) {
                const Page* before = old_->findPage(p->path);
                p->hasNewTitle = before && !before->isDraft && before->title != p->title;
            }
        }
        templates_.spreadChanges();
    }

    void renderPages() {
        for (Page* p : published_) {
            if (p->isParsed) renderBody(*p);
            const bool isThere = isOutputThere(p->url);
            if (isThere && !needsRender(*p)) {
                outputs_.push_back({p->url, *p->outputHash});
                continue;
            }
            p->outputHash = addOutput(p->url, isThere, renderPage(*p));
            stats_.pagesRendered++;
        }
    }

    bool needsRender(const Page& p) const {
        return p.isParsed || old_->configHash != configHash_ || p.layout->needsRender || std::ranges::any_of(p.body->slots, [&](const Body::Slot& slot) {
                   const Page* target = findPublished(slot.target);
                   return target && target->hasNewTitle;
               });
    }

    const Page* findPublished(std::string_view path) const {
        const auto found = byPath_.find(path);
        return found == byPath_.end() ? nullptr : found->second;
    }

    void renderBody(Page& p) {
        Body& body = p.body.emplace();
        scratch_.clear();
        renderBlocks(scratch_, body.slots, p.blocks);
        body.html = p.arena.copy(scratch_);
    }

    std::string renderPage(const Page& p) const {
        const Body& body = *p.body;
        std::string html, root, page;
        std::size_t done = 0;
        for (const Body::Slot& slot : body.slots) {
            html += body.html.substr(done, slot.at - done);
            done = slot.at;
            if (const Page* target = findPublished(slot.target)) escapeHtml(html, target->title);
        }
        html += body.html.substr(done);
        for (std::size_t i = p.depth(); i > 0; i--) root += "../";
        const std::string weight = std::to_string(p.weight);
        p.layout->render(page, pageScope({config_.title, config_.baseUrl, root, p.url, p.title, weight, html, p.tocHtml, p.tags}));
        return page;
    }

    void renderGlobalOutputs() {
        const auto add = [&](std::string_view path, std::string data) { addOutput(path, isOutputThere(path), std::move(data)); };
        add("nav.html", renderNav(config_, *templates_.find("nav"), published_));
        std::vector<Page*> byUrl = published_;
        std::ranges::sort(byUrl, {}, &Page::url);
        SearchIndex search = renderSearch(byUrl);
        add("search.json", std::move(search.json));
        add("sitemap.xml", renderSitemap(config_, byUrl));
        stats_.indexTerms = search.terms;
        stats_.termsChanged = old_ ? countChangedTerms() : search.terms;
    }

    std::size_t countChangedTerms() const {
        TermComparer comparer;
        for (const Page* p : published_) {
            if (!p->isParsed) continue;
            const Page* before = old_->findPage(p->path);
            comparer.compare(before && !before->isDraft ? before : nullptr, p);
        }
        for (const auto& before : old_->pages)
            if (!before->isDraft && !byPath_.contains(before->path)) comparer.compare(before.get(), nullptr);
        return comparer.changed();
    }

    // ---------------------------------------------------------------- outputs

    std::string outputPath(std::string_view path) const { return (options_.out + "/").append(path); }

    /// Matters only if there is a cache that says what is in the file.
    bool isOutputThere(std::string_view path) const { return old_ && isFile(outputPath(path)); }

    /// Lists an output, and plans to write it unless the file has the same bytes. Returns their hash.
    std::uint64_t addOutput(std::string_view path, bool isThere, std::string data) {
        const std::uint64_t hash = hashOf(data);
        outputs_.push_back({path, hash});
        if (isThere) {
            const auto found = old_->outputHashes.find(path);
            if (found != old_->outputHashes.end() && found->second == hash) return hash;
        }
        writes_.push_back({path, std::move(data)});
        return hash;
    }

    void writeOutputs() {
        const auto require = [&](bool isGood) {
            if (!isGood) throw Failure{category::Io, options_.out};
        };
        require(makeFolders(options_.out));
        for (const auto& [path, data] : writes_) {
            const std::string full = outputPath(path);
            require(makeFolders(full.substr(0, full.rfind('/'))));
            require(writeFile(full, data));
            stats_.outputsWritten++;
        }
    }

    /// Deletes what the last build wrote and this one did not.
    void deleteStaleOutputs() {
        std::unordered_set<std::string_view> current;
        for (const Output& o : outputs_) current.insert(o.path);
        std::vector<std::string_view> stale;
        for (const Output& o : old_->outputs)
            if (!current.contains(o.path)) stale.push_back(o.path);
        std::ranges::sort(stale);
        for (std::string_view path : stale) {
            const std::string full = outputPath(path);
            if (!isFile(full)) continue;
            if (!removeFile(full)) throw Failure{category::Io, options_.out};
            stats_.outputsDeleted++;
        }
    }

    struct Write {
        std::string_view path;
        std::string data;
    };

    const Options& options_;
    Stats stats_;
    std::unique_ptr<Cache> old_;  // None in full builds, or if it is of no use.
    Config config_;
    std::uint64_t configHash_ = 0;
    Templates templates_;
    std::vector<std::unique_ptr<Page>> parsed_;  // The other pages belong to the cache.
    std::vector<Page*> pages_;                   // By path.
    std::vector<Page*> published_;               // Those that are no drafts.
    PageMap byPath_;
    std::vector<Output> outputs_;
    std::vector<Write> writes_;
    std::string scratch_;
};

}  // namespace

void build(const Options& options) { Build(options).run(); }

}  // namespace siteb
