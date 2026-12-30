// Templates: parsed once per build, checked against what pages and the navigation have, then rendered.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace siteb {

// ---------------------------------------------------------------- what templates can show

enum class Field { SiteTitle, BaseUrl, Root, Url, Title, Weight, Body, Toc, Tags, Name, Depth, Pages, Unknown };
inline constexpr std::size_t FieldCount = static_cast<std::size_t>(Field::Unknown);

struct NavItem;
struct Template;

struct Text {
    std::string_view text;
};
struct Html {
    std::string_view html;
};
using TagList = std::span<const std::string_view>;
using NavItems = std::span<const NavItem>;
/// The first kind says that there is no such field.
using Value = std::variant<std::monostate, Text, Html, TagList, NavItems>;

/// The fields that a page, the navigation, or an element of a loop has.
class Scope {
public:
    explicit Scope(const Scope* outer = nullptr) : outer_(outer) {}

    Value& operator[](Field f) { return values_[static_cast<std::size_t>(f)]; }
    /// The value of a field here or further out.
    const Value& find(Field f) const;

private:
    std::array<Value, FieldCount> values_;
    const Scope* outer_;
};

struct NavItem {
    std::string_view title, url;
    std::string depth, weight;
    TagList tags;
};

struct PageValues {
    std::string_view siteTitle, baseUrl, root, url, title, weight, body, toc;
    TagList tags;
};
Scope pageScope(const PageValues& values);

struct NavValues {
    std::string_view siteTitle, baseUrl;
    NavItems items;
};
Scope navScope(const NavValues& values);

// ---------------------------------------------------------------- templates

struct Node {
    enum class Kind { Literal, Variable, If, Each, Partial };
    Kind kind;
    std::size_t offset;               // Of its `{{`.
    std::string_view text;            // Of a literal, or the name of a partial.
    Field field = Field::Unknown;     // Of a variable, a condition or a loop.
    std::vector<Node> body{};         // Of a condition or a loop.
    std::vector<Node> otherwise{};    // Of a condition.
    const Template* partial = nullptr;  // Set by `Templates::check`.
};

struct Template {
    std::string name;
    std::string path;  // `templates/NAME.html`
    std::string source;
    std::uint64_t hash = 0;
    std::vector<Node> nodes;
    bool isChanged = true;      // Since the last build.
    bool needsRender = true;    // This one or a partial in it is changed.

    /// Parses the source. Throws `Failure`.
    void parse();
    void render(std::string& out, const Scope& scope) const;
};

class Templates {
public:
    void add(std::unique_ptr<Template> t);
    const Template* find(std::string_view name) const { return findForChange(name); }
    Template* findForChange(std::string_view name) const;
    /// A template that pages may use.
    const Template* findForPage(std::string_view name) const;
    std::span<const std::unique_ptr<Template>> all() const { return all_; }

    /// Finds the partials and checks every template that is none, in the order of their names (m2 section 8). Throws `Failure`.
    void check();
    /// Sets `needsRender` everywhere (m3 section 5).
    void spreadChanges();

private:
    std::vector<std::unique_ptr<Template>> all_;
    std::unordered_map<std::string_view, Template*> byName_;
};

}  // namespace siteb
