#include "primality.hpp"

#include <algorithm>
#include <array>
#include <bit>

namespace toolb {

std::uint64_t multiplyModulo(std::uint64_t a, std::uint64_t b, std::uint64_t m) {
    std::uint64_t result = 0;
    a %= m;
    for (; b > 0; b >>= 1) {
        if (b & 1) result = (result + a) % m;
        a = (a + a) % m;
    }
    return result;
}

namespace {

std::uint64_t powerModulo(std::uint64_t a, std::uint64_t exponent, std::uint64_t m) {
    std::uint64_t result = 1 % m;
    a %= m;
    for (; exponent > 0; exponent >>= 1) {
        if (exponent & 1) result = multiplyModulo(result, a, m);
        a = multiplyModulo(a, a, m);
    }
    return result;
}

}  // namespace

bool isPrime(std::uint64_t n) {
    constexpr std::array<std::uint64_t, 12> Bases{2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37};
    if (n < 2) return false;
    for (std::uint64_t p : Bases)
        if (n % p == 0) return n == p;
    const int twos = std::countr_zero(n - 1);
    return std::ranges::all_of(Bases, [&](std::uint64_t base) {
        std::uint64_t x = powerModulo(base, (n - 1) >> twos, n);
        if (x == 1) return true;
        for (int i = 1; x != n - 1; i++) {
            if (i >= twos) return false;
            x = multiplyModulo(x, x, n);
        }
        return true;
    });
}

}  // namespace toolb
