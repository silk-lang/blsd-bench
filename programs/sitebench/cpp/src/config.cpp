#include <algorithm>

#include "failure.hpp"
#include "site.hpp"
#include "text.hpp"

namespace siteb {
namespace {

bool isBaseUrl(std::string_view s) {
    const auto isBad = [](char c) { return static_cast<unsigned char>(c) <= 0x20 || c == '"' || c == '<' || c == '>'; };
    return (s.starts_with("http://") || s.starts_with("https://")) && s.ends_with('/') && std::ranges::none_of(s, isBad);
}

}  // namespace

void Config::parse() {
    const auto fail = [](std::string_view category, std::size_t offset) { return Failure{category, "site.conf", offset}; };
    if (const auto bad = findInvalidUtf8(source)) throw fail(category::BadUtf8, *bad);
    bool hasTitle = false, hasUrl = false;
    for (std::string_view line : splitLines(source)) {
        if (isBlank(line)) continue;
        const std::size_t offset = offsetIn(source, line);
        const auto entry = parseEntry(line);
        if (entry && entry->key == "title" && !hasTitle) {
            if (entry->value.empty()) throw fail(category::BadValue, offset);
            title = entry->value;
            hasTitle = true;
        } else if (entry && entry->key == "base_url" && !hasUrl) {
            if (!isBaseUrl(entry->value)) throw fail(category::BadValue, offset);
            baseUrl = entry->value;
            hasUrl = true;
        } else {
            throw fail(category::Config, offset);
        }
    }
    if (!hasTitle || !hasUrl) throw fail(category::Config, source.size());
}

}  // namespace siteb
