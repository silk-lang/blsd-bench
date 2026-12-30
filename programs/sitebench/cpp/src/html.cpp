#include "html.hpp"

#include <array>

#include "text.hpp"

namespace siteb {
namespace {

/// Adds `s`, with the bytes replaced for which `replace` returns something.
template <typename Replace>
void appendReplaced(std::string& out, std::string_view s, Replace replace) {
    std::size_t done = 0;
    for (std::size_t i = 0; i < s.size(); i++) {
        const auto replacement = replace(s[i]);
        if (replacement.empty()) continue;
        out += s.substr(done, i - done);
        out += replacement;
        done = i + 1;
    }
    out += s.substr(done);
}

constexpr std::string_view htmlEntity(char c) {
    switch (c) {
    case '&': return "&amp;";
    case '<': return "&lt;";
    case '>': return "&gt;";
    case '"': return "&quot;";
    default: return {};
    }
}

}  // namespace

void escapeHtml(std::string& out, std::string_view s) { appendReplaced(out, s, htmlEntity); }

void escapeXml(std::string& out, std::string_view s) {
    appendReplaced(out, s, [](char c) { return c == '\'' ? std::string_view("&apos;") : htmlEntity(c); });
}

void appendJson(std::string& out, std::string_view s) {
    out += '"';
    std::array<char, 6> code{'\\', 'u', '0', '0'};
    appendReplaced(out, s, [&](char c) -> std::string_view {
        constexpr std::string_view Hex = "0123456789abcdef";
        const auto byte = static_cast<unsigned char>(c);
        if (c == '"') return "\\\"";
        if (c == '\\') return "\\\\";
        if (byte >= 0x20) return {};
        code[4] = Hex[byte >> 4];
        code[5] = Hex[byte & 15];
        return {code.data(), code.size()};
    });
    out += '"';
}

std::string slugOf(std::string_view text) {
    std::string slug;
    for (char c : text) {
        if (isUpper(c)) slug += static_cast<char>(c + ('a' - 'A'));
        else if (isLower(c) || isDigit(c) || c == '_' || static_cast<unsigned char>(c) >= 0x80) slug += c;
        else if ((c == '-' || isSpace(c) || c == '\n') && !slug.empty() && slug.back() != '-') slug += '-';
    }
    if (slug.ends_with('-')) slug.pop_back();
    return slug.empty() ? "section" : slug;
}

}  // namespace siteb
