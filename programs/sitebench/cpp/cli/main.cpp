// siteb, the C++ port of Sitebench.
#include <cstdio>
#include <new>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "build.hpp"
#include "failure.hpp"

namespace {

/// `build SRC` and then options with a value, each at most once.
std::optional<siteb::Options> parseArgs(std::span<const std::string_view> args) {
    if (args.size() < 2 || args[0] != "build" || args[1].empty()) return std::nullopt;
    siteb::Options options;
    options.src = args[1];
    std::string mode;
    for (args = args.subspan(2); !args.empty(); args = args.subspan(2)) {
        std::string* value = args[0] == "--out"     ? &options.out
                             : args[0] == "--cache" ? &options.cache
                             : args[0] == "--mode"  ? &mode
                             : args[0] == "--stats" ? &options.stats
                                                    : nullptr;
        if (!value || !value->empty() || args.size() < 2 || args[1].empty()) return std::nullopt;
        *value = args[1];
    }
    if (options.out.empty() || options.cache.empty()) return std::nullopt;
    if (!mode.empty() && mode != "full" && mode != "incremental") return std::nullopt;
    options.isIncremental = mode == "incremental";
    return options;
}

int fail(const siteb::Failure& f) {
    std::fprintf(stderr, "error %.*s %s %zu\n", static_cast<int>(f.category.size()), f.category.data(), f.path.c_str(), f.offset);
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    const std::vector<std::string_view> args(argv + (argc > 0 ? 1 : 0), argv + argc);
    try {
        const auto options = parseArgs(args);
        if (!options) {
            std::fputs("error usage - 0\n", stderr);
            return 2;
        }
        siteb::build(*options);
    } catch (const siteb::Failure& f) {
        return fail(f);
    } catch (const std::bad_alloc&) {
        return fail({siteb::category::Io, "-"});
    }
    return 0;
}
