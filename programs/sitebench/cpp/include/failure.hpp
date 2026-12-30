// Errors, printed as `error CATEGORY PATH OFFSET` (m1 section 5, m2 section 10).
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace siteb {

/// Thrown where a problem shows up and printed by `main`.
struct Failure {
    std::string_view category;
    std::string path;        // Relative to SRC, or as given for OUT, CACHE and the stats.
    std::size_t offset = 0;  // Where in the file, in bytes.
};

namespace category {
inline constexpr std::string_view MissingInput = "missing-input", BadUtf8 = "bad-utf8", FrontMatter = "front-matter", MissingTitle = "missing-title",
                                  BadValue = "bad-value", Template = "template", Io = "io", BadPath = "bad-path", Config = "config",
                                  TemplateCycle = "template-cycle", UnclosedFence = "unclosed-fence", TooDeep = "too-deep",
                                  OutputCollision = "output-collision", BrokenLink = "broken-link", BrokenAnchor = "broken-anchor";
}  // namespace category

}  // namespace siteb
