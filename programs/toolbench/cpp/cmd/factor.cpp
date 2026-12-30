#include "commands.hpp"

#include <algorithm>
#include <numeric>
#include <string>
#include <vector>

#include "diag.hpp"
#include "lines.hpp"
#include "numbers.hpp"
#include "options.hpp"
#include "primality.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

/// Finds a factor of a number that is not prime, with the method of Pollard.
std::uint64_t findFactor(std::uint64_t n) {
    if (n % 2 == 0) return 2;
    for (std::uint64_t c = 1;; c++) {
        const auto step = [&](std::uint64_t x) { return (multiplyModulo(x, x, n) + c) % n; };
        std::uint64_t x = 2, y = 2, divisor = 1;
        while (divisor == 1) {
            x = step(x);
            y = step(step(y));
            divisor = std::gcd(x > y ? x - y : y - x, n);
        }
        if (divisor != n) return divisor;
    }
}

void collectLargeFactors(std::uint64_t n, std::vector<std::uint64_t>& factors) {
    if (isPrime(n)) return factors.push_back(n);
    const std::uint64_t divisor = findFactor(n);
    collectLargeFactors(divisor, factors);
    collectLargeFactors(n / divisor, factors);
}

std::vector<std::uint64_t> factorsOf(std::uint64_t n) {
    std::vector<std::uint64_t> factors;
    if (n < 2) return factors;
    for (std::uint64_t p = 2; p < 1000; p++)
        for (; n % p == 0; n /= p) factors.push_back(p);
    if (n > 1) collectLargeFactors(n, factors);
    std::ranges::sort(factors);
    return factors;
}

bool printFactors(std::string_view text) {
    const auto n = parseCount(text);
    if (!n) {
        diag("invalid number: " + std::string(text));
        return false;
    }
    out.print(*n, ':');
    for (std::uint64_t factor : factorsOf(static_cast<std::uint64_t>(*n))) out.print(' ', factor);
    out.put('\n');
    return true;
}

}  // namespace

int runFactor(Args args) {
    const Args operands = operandsOnly(args);
    bool isWell = true;
    for (const std::string& operand : operands) isWell &= printFactors(operand);
    if (operands.empty()) {
        const std::string data = readInput("-");
        for (auto at = data.begin(); (at = std::find_if_not(at, data.end(), isSpace)) != data.end();) {
            const auto end = std::find_if(at, data.end(), isSpace);
            isWell &= printFactors({at, end});
            at = end;
        }
    }
    return isWell ? 0 : 2;
}

}  // namespace toolb
