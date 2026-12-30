#include "commands.hpp"

#include <cstdint>
#include <string>

#include "diag.hpp"
#include "options.hpp"

namespace toolb {
namespace {

/// What is wrong with a path. Nothing if it is fine.
std::string_view problemWith(std::string_view path, bool isPortable) {
    if (path.size() > (isPortable ? 255u : 4095u)) return "name too long";
    for (std::string_view rest = path;;) {
        const std::size_t slash = rest.find('/');
        if (rest.substr(0, slash).size() > (isPortable ? 14u : 255u)) return "component too long";
        if (slash == rest.npos) break;
        rest.remove_prefix(slash + 1);
    }
    constexpr std::string_view Portable = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-/";
    if (isPortable && path.find_first_not_of(Portable) != path.npos) return "nonportable character";
    return {};
}

}  // namespace

int runPathchk(Args args) {
    Options options(args, "p");
    bool isPortable = false;
    while (options.next()) isPortable = true;
    expectOperands(options.operands(), 1, SIZE_MAX);
    int status = 0;
    for (const std::string& path : options.operands()) {
        const std::string_view problem = problemWith(path, isPortable);
        if (path.empty()) diag("empty file name");
        else if (!problem.empty()) FileError(path, problem).report();
        else continue;
        status = 1;
    }
    return status;
}

}  // namespace toolb
