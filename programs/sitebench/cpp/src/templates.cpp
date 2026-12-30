#include "templates.hpp"

#include <algorithm>

#include "failure.hpp"
#include "html.hpp"
#include "text.hpp"

namespace siteb {
namespace {

constexpr std::array<std::string_view, FieldCount> FieldNames{"site_title", "base_url", "root", "url",  "title", "weight",
                                                              "body",       "toc",      "tags", "name", "depth", "pages"};

Field fieldOf(std::string_view name) { return static_cast<Field>(std::ranges::find(FieldNames, name) - FieldNames.begin()); }

bool isIdentifier(std::string_view s) {
    return !s.empty() && !isDigit(s[0]) && std::ranges::all_of(s, [](char c) { return isLower(c) || c == '_' || isDigit(c); });
}

// ---------------------------------------------------------------- parsing

class Parser {
public:
    explicit Parser(Template& t) : path_(t.path), source_(t.source) {}

    void run(std::vector<Node>& nodes) { sequence(nodes, nullptr, false); }

private:
    enum class End { File, Else, Close };

    /// Parses up to the end of the block that `open` starts, or of the file.
    End sequence(std::vector<Node>& nodes, const Node* open, bool isElse) {
        for (;;) {
            const std::size_t start = source_.find("{{", position_);
            const std::size_t end = start == source_.npos ? start : source_.find("}}", start + 2);
            if (start != source_.npos && end == source_.npos) throw fail(start);
            const std::string_view literal = source_.substr(position_, start == source_.npos ? start : start - position_);
            if (start == source_.npos) {
                if (open) throw fail(open->offset);
                if (!literal.empty()) nodes.push_back({Node::Kind::Literal, position_, literal});
                return End::File;
            }
            if (!literal.empty()) nodes.push_back({Node::Kind::Literal, position_, literal});
            position_ = end + 2;
            const std::string_view tag = trimSpaces(source_.substr(start + 2, end - start - 2));
            if (tag == "else") {
                if (!open || open->kind != Node::Kind::If || isElse) throw fail(start);
                return End::Else;
            }
            if (tag == "/if" || tag == "/each") {
                if (!open || open->kind != (tag == "/if" ? Node::Kind::If : Node::Kind::Each)) throw fail(start);
                return End::Close;
            }
            nodes.push_back(node(tag, start));
        }
    }

    Node node(std::string_view tag, std::size_t start) {
        const auto named = [&](Node::Kind kind, std::string_view name) {
            if (!isIdentifier(name)) throw fail(start);
            return Node{.kind = kind, .offset = start, .text = {}, .field = fieldOf(name)};
        };
        if (tag.starts_with("#if ")) {
            Node n = named(Node::Kind::If, trimSpaces(tag.substr(4)));
            if (sequence(n.body, &n, false) == End::Else) sequence(n.otherwise, &n, true);
            return n;
        }
        if (tag.starts_with("#each ")) {
            Node n = named(Node::Kind::Each, trimSpaces(tag.substr(6)));
            sequence(n.body, &n, false);
            return n;
        }
        if (tag.starts_with('>')) {
            const std::string_view name = trimSpaces(tag.substr(1));
            if (!isName(name)) throw fail(start);
            return {Node::Kind::Partial, start, name};
        }
        return named(Node::Kind::Variable, tag);
    }

    Failure fail(std::size_t offset) const { return {category::Template, path_, offset}; }

    const std::string& path_;
    std::string_view source_;
    std::size_t position_ = 0;
};

// ---------------------------------------------------------------- loops

Scope tagScope(std::string_view tag, const Scope& outer) {
    Scope s(&outer);
    s[Field::Name] = Text{tag};
    return s;
}

Scope itemScope(const NavItem& item, const Scope& outer) {
    Scope s(&outer);
    s[Field::Title] = Text{item.title};
    s[Field::Url] = Text{item.url};
    s[Field::Depth] = Text{item.depth};
    s[Field::Weight] = Text{item.weight};
    s[Field::Tags] = item.tags;
    return s;
}

// ---------------------------------------------------------------- checks

/// Checks with empty values, since only their kinds matter.
class Checker {
public:
    explicit Checker(const Templates& templates) : templates_(templates) {}

    void check(Template& t, const Scope& scope) {
        including_.push_back(&t);
        check(t, t.nodes, scope);
        including_.pop_back();
    }

private:
    void check(const Template& t, std::vector<Node>& nodes, const Scope& scope) {
        for (Node& n : nodes) check(t, n, scope);
    }

    void check(const Template& t, Node& n, const Scope& scope) {
        const Value& value = scope.find(n.field);
        const auto require = [&](bool isGood) {
            if (!isGood) throw Failure{category::Template, t.path, n.offset};
        };
        switch (n.kind) {
        case Node::Kind::Literal: break;
        case Node::Kind::Variable: require(std::holds_alternative<Text>(value) || std::holds_alternative<Html>(value)); break;
        case Node::Kind::If:
            require(!std::holds_alternative<std::monostate>(value));
            check(t, n.body, scope);
            check(t, n.otherwise, scope);
            break;
        case Node::Kind::Each:
            require(std::holds_alternative<TagList>(value) || std::holds_alternative<NavItems>(value));
            check(t, n.body, std::holds_alternative<TagList>(value) ? tagScope({}, scope) : itemScope({}, scope));
            break;
        case Node::Kind::Partial:
            Template* partial = templates_.findForChange(n.text);
            require(partial != nullptr);
            if (std::ranges::find(including_, partial) != including_.end()) throw Failure{category::TemplateCycle, t.path, n.offset};
            n.partial = partial;
            check(*partial, scope);
            break;
        }
    }

    const Templates& templates_;
    std::vector<const Template*> including_;
};

// ---------------------------------------------------------------- rendering

bool isTrue(const Value& value) {
    if (const auto* text = std::get_if<Text>(&value)) return !text->text.empty();
    if (const auto* html = std::get_if<Html>(&value)) return !html->html.empty();
    if (const auto* tags = std::get_if<TagList>(&value)) return !tags->empty();
    if (const auto* items = std::get_if<NavItems>(&value)) return !items->empty();
    return false;
}

void render(std::string& out, const std::vector<Node>& nodes, const Scope& scope) {
    for (const Node& n : nodes) {
        switch (n.kind) {
        case Node::Kind::Literal: out += n.text; break;
        case Node::Kind::Variable: {
            const Value& value = scope.find(n.field);
            if (const auto* html = std::get_if<Html>(&value)) out += html->html;
            else if (const auto* text = std::get_if<Text>(&value)) escapeHtml(out, text->text);
            break;
        }
        case Node::Kind::If: render(out, isTrue(scope.find(n.field)) ? n.body : n.otherwise, scope); break;
        case Node::Kind::Each: {
            const Value& value = scope.find(n.field);
            if (const auto* tags = std::get_if<TagList>(&value))
                for (std::string_view tag : *tags) render(out, n.body, tagScope(tag, scope));
            else if (const auto* items = std::get_if<NavItems>(&value))
                for (const NavItem& item : *items) render(out, n.body, itemScope(item, scope));
            break;
        }
        case Node::Kind::Partial: n.partial->render(out, scope); break;
        }
    }
}

/// True if any template in here is changed. `seen` has those that are not.
bool hasChange(const Template& t, std::vector<const Template*>& seen);

bool hasChange(const std::vector<Node>& nodes, std::vector<const Template*>& seen) {
    return std::ranges::any_of(nodes, [&](const Node& n) {
        return (n.partial && hasChange(*n.partial, seen)) || hasChange(n.body, seen) || hasChange(n.otherwise, seen);
    });
}

bool hasChange(const Template& t, std::vector<const Template*>& seen) {
    if (std::ranges::find(seen, &t) != seen.end()) return false;
    seen.push_back(&t);
    return t.isChanged || hasChange(t.nodes, seen);
}

}  // namespace

const Value& Scope::find(Field f) const {
    static const Value None;
    if (f == Field::Unknown) return None;
    for (const Scope* s = this; s; s = s->outer_) {
        const Value& value = s->values_[static_cast<std::size_t>(f)];
        if (!std::holds_alternative<std::monostate>(value)) return value;
    }
    return None;
}

Scope pageScope(const PageValues& v) {
    Scope s;
    s[Field::SiteTitle] = Text{v.siteTitle};
    s[Field::BaseUrl] = Text{v.baseUrl};
    s[Field::Root] = Text{v.root};
    s[Field::Url] = Text{v.url};
    s[Field::Title] = Text{v.title};
    s[Field::Weight] = Text{v.weight};
    s[Field::Body] = Html{v.body};
    s[Field::Toc] = Html{v.toc};
    s[Field::Tags] = v.tags;
    return s;
}

Scope navScope(const NavValues& v) {
    Scope s;
    s[Field::SiteTitle] = Text{v.siteTitle};
    s[Field::BaseUrl] = Text{v.baseUrl};
    s[Field::Root] = Text{};
    s[Field::Pages] = v.items;
    return s;
}

void Template::parse() { Parser(*this).run(nodes); }

void Template::render(std::string& out, const Scope& scope) const { siteb::render(out, nodes, scope); }

void Templates::add(std::unique_ptr<Template> t) {
    byName_.emplace(t->name, t.get());
    all_.push_back(std::move(t));
}

Template* Templates::findForChange(std::string_view name) const {
    const auto found = byName_.find(name);
    return found == byName_.end() ? nullptr : found->second;
}

const Template* Templates::findForPage(std::string_view name) const { return name == "nav" || name.starts_with('_') ? nullptr : find(name); }

void Templates::check() {
    std::vector<Template*> sorted;
    for (const auto& t : all_)
        if (!t->name.starts_with('_')) sorted.push_back(t.get());
    std::ranges::sort(sorted, {}, &Template::name);
    Checker checker(*this);
    for (Template* t : sorted) checker.check(*t, t->name == "nav" ? navScope({}) : pageScope({}));
}

void Templates::spreadChanges() {
    for (const auto& t : all_) {
        std::vector<const Template*> seen;
        t->needsRender = hasChange(*t, seen);
    }
}

}  // namespace siteb
