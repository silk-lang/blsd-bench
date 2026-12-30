#include <string_view>
#include <utility>

#include "build.hpp"

namespace siteb {

std::string Stats::text() const {
    const std::pair<std::string_view, std::uint64_t> all[] = {
        {"files_discovered", filesDiscovered}, {"bytes_read", bytesRead},           {"pages_parsed", pagesParsed},       {"pages_rendered", pagesRendered},
        {"outputs_written", outputsWritten},   {"outputs_deleted", outputsDeleted}, {"links_resolved", linksResolved},   {"index_terms", indexTerms},
        {"terms_changed", termsChanged},       {"cache_used", cacheUsed},           {"cache_bytes", cacheBytes},
    };
    std::string out;
    for (const auto& [name, value] : all) (((out += name) += ' ') += std::to_string(value)) += '\n';
    return out;
}

}  // namespace siteb
