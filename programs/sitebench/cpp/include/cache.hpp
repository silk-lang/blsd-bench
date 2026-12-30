// What incremental builds know of the last one (m3 section 2): one file with a checksum, CACHE/siteb.cache.
#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "page.hpp"
#include "templates.hpp"

namespace siteb {

/// An output with the hash of what was last written to it.
struct Output {
    std::string_view path;  // Relative to OUT.
    std::uint64_t hash;
};

/// Everything in here points into `data`, so pages can use the facts as they are.
struct Cache {
    std::string data;
    std::uint64_t configHash = 0;
    std::unordered_map<std::string_view, std::uint64_t> templates;  // Hashes by name.
    std::vector<std::unique_ptr<Page>> pages;                       // By path, drafts too.
    std::unordered_map<std::string_view, Page*> pageByPath;
    std::vector<Output> outputs;
    std::unordered_map<std::string_view, std::uint64_t> outputHashes;  // By path.

    /// None if there is no cache, or if it is damaged, of another version or for another OUT.
    static std::unique_ptr<Cache> load(const std::string& folder, std::string_view out, Vocabulary& vocabulary);

    const Page* findPage(std::string_view path) const {
        const auto found = pageByPath.find(path);
        return found == pageByPath.end() ? nullptr : found->second;
    }
};

struct CacheContent {
    std::string_view out;
    std::uint64_t configHash;
    const Templates& templates;
    const Vocabulary& vocabulary;
    std::span<Page* const> pages;
    std::span<const Output> outputs;
};
/// Replaces the cache. False if that fails.
bool saveCache(const std::string& folder, const CacheContent& content);

}  // namespace siteb
