#include "commands.hpp"

#include <algorithm>
#include <vector>

#include "numbers.hpp"
#include "options.hpp"
#include "primality.hpp"
#include "stream.hpp"

namespace toolb {
namespace {

std::uint64_t squareRoot(std::uint64_t n) {
    std::uint64_t low = 0, high = 1'000'000'000;  // Numbers have at most 18 digits.
    while (low < high) {
        const std::uint64_t middle = low + (high - low + 1) / 2;
        if (middle * middle <= n) low = middle;
        else high = middle - 1;
    }
    return low;
}

std::vector<std::uint64_t> primesUpTo(std::uint64_t last) {
    std::vector<char> isComposite(last + 1);
    std::vector<std::uint64_t> primes;
    for (std::uint64_t n = 2; n <= last; n++) {
        if (isComposite[n]) continue;
        primes.push_back(n);
        for (std::uint64_t i = n * n; i <= last; i += n) isComposite[i] = true;
    }
    return primes;
}

/// The sieve of Eratosthenes, a segment at a time.
void sieve(std::uint64_t first, std::uint64_t last, std::uint64_t root) {
    constexpr std::uint64_t SegmentSize = 1 << 20;
    const std::vector<std::uint64_t> primes = primesUpTo(root);
    std::vector<char> isComposite;
    for (std::uint64_t begin = first; begin <= last; begin += SegmentSize) {
        const std::uint64_t size = std::min(SegmentSize, last - begin + 1);
        isComposite.assign(size, false);
        for (std::uint64_t p : primes)
            for (std::uint64_t i = std::max(p * p, (begin + p - 1) / p * p) - begin; i < size; i += p) isComposite[i] = true;
        for (std::uint64_t i = 0; i < size; i++)
            if (!isComposite[i]) out.print(begin + i, '\n');
    }
}

}  // namespace

int runPrimes(Args args) {
    const Args operands = operandsOnly(args);
    expectOperands(operands, 2, 2);
    const auto first = static_cast<std::uint64_t>(std::max<std::int64_t>(countArgument(operands[0]), 2));
    const auto last = static_cast<std::uint64_t>(countArgument(operands[1]));
    if (last < first) return 0;
    constexpr std::uint64_t LargestRoot = 2'000'000;  // With larger ones, a sieve would not pay off.
    if (const std::uint64_t root = squareRoot(last); root <= LargestRoot) {
        sieve(first, last, root);
        return 0;
    }
    for (std::uint64_t n = first; n <= last; n++)
        if (isPrime(n)) out.print(n, '\n');
    return 0;
}

}  // namespace toolb
