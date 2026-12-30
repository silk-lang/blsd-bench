// One build of a site.
#pragma once

#include <cstdint>
#include <string>

namespace siteb {

struct Options {
    std::string src, out, cache;
    std::string stats;  // Empty if nobody asked for them.
    bool isIncremental = false;
};

/// What a build did (m2 section 11, m3 section 6).
struct Stats {
    std::uint64_t filesDiscovered = 0, bytesRead = 0, pagesParsed = 0, pagesRendered = 0, outputsWritten = 0, outputsDeleted = 0;
    std::uint64_t linksResolved = 0, indexTerms = 0, termsChanged = 0, cacheUsed = 0, cacheBytes = 0;

    /// Lines of a name and a number.
    std::string text() const;
};

/// Checks everything before it writes to OUT. Throws `Failure`.
void build(const Options& options);

}  // namespace siteb
