#include "commands.hpp"

#include <optional>
#include <string>
#include <string_view>

#include "diag.hpp"
#include "files.hpp"
#include "numbers.hpp"
#include "options.hpp"

namespace toolb {
namespace {

std::int64_t numberFrom(const std::string& s) {
    const auto v = parseInteger(s);
    if (!v) usage("invalid number: ", s);
    return *v;
}

/// Nothing if there is no such operator.
std::optional<bool> unary(const std::string& operation, const std::string& x) {
    if (operation == "-n") return !x.empty();
    if (operation == "-z") return x.empty();
    if (operation.size() != 2 || operation[0] != '-' || std::string_view("efdhLps").find(operation[1]) == std::string_view::npos) return std::nullopt;
    const bool isAboutLink = operation == "-h" || operation == "-L";
    const auto status = findStatus(x, !isAboutLink);
    if (!status) return false;
    switch (operation[1]) {
    case 'e': return true;
    case 'f': return S_ISREG(status->st_mode);
    case 'd': return S_ISDIR(status->st_mode);
    case 'p': return S_ISFIFO(status->st_mode);
    case 's': return status->st_size > 0;
    default: return S_ISLNK(status->st_mode);
    }
}

std::optional<bool> binary(const std::string& x, const std::string& operation, const std::string& y) {
    if (operation == "=") return x == y;
    if (operation == "!=") return x != y;
    for (const std::string_view known : {"-eq", "-ne", "-lt", "-le", "-gt", "-ge"}) {
        if (operation != known) continue;
        const std::int64_t a = numberFrom(x), b = numberFrom(y);
        if (known == "-eq") return a == b;
        if (known == "-ne") return a != b;
        if (known == "-lt") return a < b;
        if (known == "-le") return a <= b;
        if (known == "-gt") return a > b;
        return a >= b;
    }
    return std::nullopt;
}

/// What an expression means depends on how many arguments it has.
bool evaluate(Args args) {
    const std::size_t n = args.size();
    if (n == 0) return false;
    if (n == 1) return !args[0].empty();
    if (n > 4) usage("extra operand: ", args[4]);
    if (n == 3)
        if (const auto result = binary(args[0], args[1], args[2])) return *result;
    if (args[0] == "!") return !evaluate(args.subspan(1));
    if (n == 2)
        if (const auto result = unary(args[0], args[1])) return *result;
    if (n > 2 && args[0] == "(" && args[n - 1] == ")") return evaluate(args.subspan(1, n - 2));
    usage("invalid argument: ", args[n == 3 ? 1 : 0]);
}

}  // namespace

int runTest(Args args) { return evaluate(args) ? 0 : 1; }

}  // namespace toolb
