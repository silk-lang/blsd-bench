// The file is: the magic, the length of the payload, the payload, and a hash of everything before.
// Hashes and that length have 8 bytes, least significant first. Other numbers are LEB128, and strings follow their length.
#include "cache.hpp"

#include "files.hpp"
#include "text.hpp"

namespace siteb {
namespace {

constexpr std::string_view FileName = "/siteb.cache";
constexpr std::string_view Magic = "SITEBC03";
constexpr std::string_view Schema = "siteb-cpp-cache-m3.1";
constexpr std::size_t HeaderSize = 16, ChecksumSize = 8;

enum Flag : unsigned { IsDraft = 1, HasTemplate = 2, HasBody = 4, HasOutputHash = 8, AllFlags = 15 };

class Writer {
public:
    explicit Writer(std::string_view start) : data_(start) {}

    void fixed(std::uint64_t v) {
        for (int shift = 0; shift < 64; shift += 8) byte(static_cast<unsigned>(v >> shift & 0xFF));
    }
    void number(std::uint64_t v) {
        for (; v >= 0x80; v >>= 7) byte(static_cast<unsigned>(v & 0x7F) | 0x80);
        byte(static_cast<unsigned>(v));
    }
    void byte(unsigned v) { data_ += static_cast<char>(static_cast<unsigned char>(v)); }
    void string(std::string_view s) {
        number(s.size());
        data_ += s;
    }
    /// The number of elements, and then each one.
    template <typename Range, typename Write>
    void list(const Range& range, Write write) {
        number(std::size(range));
        for (const auto& x : range) write(x);
    }

    void page(const Page& p, const Vocabulary& vocabulary) {
        string(p.path);
        fixed(p.hash);
        byte(p.isDraft * IsDraft | p.templateOffset.has_value() * HasTemplate | p.body.has_value() * HasBody | p.outputHash.has_value() * HasOutputHash);
        string(p.title);
        // The sign goes last.
        number(p.weight < 0 ? static_cast<std::uint64_t>(-(p.weight + 1)) << 1 | 1 : static_cast<std::uint64_t>(p.weight) << 1);
        list(p.tags, [&](std::string_view tag) { string(tag); });
        string(p.templateName);
        if (p.templateOffset) number(*p.templateOffset);
        list(p.anchors, [&](std::string_view anchor) { string(anchor); });
        string(p.tocHtml);
        list(p.links, [&](const LinkRef& link) {
            number(link.offset);
            byte(link.isPageLink);
            string(link.target);
        });
        list(p.terms, [&](const TermCount& t) {
            string(vocabulary[t.word]);
            number(t.count);
        });
        if (p.body) {
            string(p.body->html);
            list(p.body->slots, [&](const Body::Slot& slot) {
                number(slot.at);
                string(slot.target);
            });
        }
        if (p.outputHash) fixed(*p.outputHash);
    }

    const std::string& data() const { return data_; }
    std::size_t size() const { return data_.size(); }

    /// Leaves room for a number of 8 bytes that is only known later.
    std::size_t reserveFixed() {
        const std::size_t at = size();
        fixed(0);
        return at;
    }
    void setFixed(std::size_t at, std::uint64_t v) {
        for (int shift = 0; shift < 64; shift += 8) data_[at++] = static_cast<char>(static_cast<unsigned char>(v >> shift & 0xFF));
    }

private:
    std::string data_;
};

/// Thrown by `Reader` where the file makes no sense.
struct Damaged {};

class Reader {
public:
    explicit Reader(std::string_view data) : rest_(data) {}

    bool atEnd() const { return rest_.empty(); }

    static void require(bool isGood) {
        if (!isGood) throw Damaged{};
    }

    std::string_view take(std::size_t n) {
        require(n <= rest_.size());
        const std::string_view s = rest_.substr(0, n);
        rest_.remove_prefix(n);
        return s;
    }
    unsigned byte() { return static_cast<unsigned char>(take(1)[0]); }
    std::uint64_t fixed() {
        std::uint64_t v = 0;
        int shift = 0;
        for (char c : take(8)) {
            v |= std::uint64_t{static_cast<unsigned char>(c)} << shift;
            shift += 8;
        }
        return v;
    }
    std::uint64_t number() {
        std::uint64_t v = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            const unsigned b = byte();
            v |= std::uint64_t{b & 0x7F} << shift;
            if (b < 0x80) return v;
        }
        throw Damaged{};
    }
    std::string_view string() { return take(size()); }
    /// Reads the number of elements and calls `read`.
    template <typename Range, typename Read>
    void list(Range& range, Read read) {
        const std::size_t n = size();
        range.reserve(n);
        for (std::size_t i = 0; i < n; i++) read();
    }

    std::unique_ptr<Page> page(Vocabulary& vocabulary) {
        const std::string_view path = string();
        require(path.size() >= std::string_view("content/x.md").size() && path.starts_with("content/") && path.ends_with(".md") && path.find('\0') == path.npos);
        auto p = std::make_unique<Page>(std::string(path));
        p->hash = fixed();
        const unsigned flags = byte();
        require((flags & ~unsigned{AllFlags}) == 0);
        p->isDraft = flags & IsDraft;
        p->title = string();
        const std::uint64_t weight = number();
        require(weight <= 4000000);
        p->weight = weight & 1 ? -static_cast<long>(weight >> 1) - 1 : static_cast<long>(weight >> 1);
        list(p->tags, [&] { p->tags.push_back(string()); });
        p->templateName = string();
        if (flags & HasTemplate) p->templateOffset = static_cast<std::size_t>(number());
        list(p->anchors, [&] { p->anchors.insert(string()); });
        p->tocHtml = string();
        list(p->links, [&] {
            const auto offset = static_cast<std::size_t>(number());
            const unsigned kind = byte();
            const std::string_view target = string();
            require(kind <= 1 && !target.empty());
            p->links.push_back({offset, kind == 1, target, nullptr});
        });
        list(p->terms, [&] {
            const std::string_view word = string();
            p->terms.push_back({vocabulary.add(word), static_cast<std::size_t>(number())});
        });
        if (flags & HasBody) {
            Body& body = p->body.emplace();
            body.html = string();
            list(body.slots, [&] {
                const std::uint64_t at = number();
                require(at <= body.html.size() && (body.slots.empty() || at >= body.slots.back().at));
                body.slots.push_back({static_cast<std::size_t>(at), string()});
            });
        }
        if (flags & HasOutputHash) p->outputHash = fixed();
        return p;
    }

private:
    /// Of a string or a list, whose elements have at least one byte each.
    std::size_t size() {
        const std::uint64_t n = number();
        require(n <= rest_.size());
        return static_cast<std::size_t>(n);
    }

    std::string_view rest_;
};

void parse(Cache& cache, std::string_view out, Vocabulary& vocabulary) {
    const std::string_view data = cache.data;
    Reader::require(data.size() >= HeaderSize + ChecksumSize && data.starts_with(Magic));
    const std::string_view hashed = data.substr(0, data.size() - ChecksumSize), payload = hashed.substr(HeaderSize);
    Reader::require(Reader(data.substr(Magic.size())).fixed() == payload.size());
    Reader::require(Reader(data.substr(hashed.size())).fixed() == hashOf(hashed));

    Reader r(payload);
    Reader::require(r.string() == Schema);
    Reader::require(r.string() == out);
    cache.configHash = r.fixed();
    r.list(cache.templates, [&] {
        const std::string_view name = r.string();
        cache.templates[name] = r.fixed();
    });
    r.list(cache.pages, [&] {
        const Page& p = *cache.pages.emplace_back(r.page(vocabulary));
        cache.pageByPath[p.path] = cache.pages.back().get();
    });
    r.list(cache.outputs, [&] {
        const std::string_view path = r.string();
        const Output& o = cache.outputs.emplace_back(Output{path, r.fixed()});
        cache.outputHashes[o.path] = o.hash;
    });
    Reader::require(r.atEnd());
}

}  // namespace

std::unique_ptr<Cache> Cache::load(const std::string& folder, std::string_view out, Vocabulary& vocabulary) {
    const std::string path = folder + std::string(FileName);
    if (!isFile(path)) return nullptr;
    auto data = readFile(path);
    if (!data) return nullptr;
    auto cache = std::make_unique<Cache>();
    cache->data = std::move(*data);
    try {
        parse(*cache, out, vocabulary);
    } catch (const Damaged&) {
        return nullptr;
    }
    return cache;
}

bool saveCache(const std::string& folder, const CacheContent& content) {
    Writer file(Magic);
    const std::size_t length = file.reserveFixed();
    file.string(Schema);
    file.string(content.out);
    file.fixed(content.configHash);
    file.list(content.templates.all(), [&](const std::unique_ptr<Template>& t) {
        file.string(t->name);
        file.fixed(t->hash);
    });
    file.list(content.pages, [&](const Page* p) { file.page(*p, content.vocabulary); });
    file.list(content.outputs, [&](const Output& o) {
        file.string(o.path);
        file.fixed(o.hash);
    });
    file.setFixed(length, file.size() - HeaderSize);
    file.fixed(hashOf(file.data()));

    const std::string path = folder + std::string(FileName), temporary = path + ".tmp";
    return makeFolders(folder) && writeFile(temporary, file.data()) && renameFile(temporary, path);
}

}  // namespace siteb
