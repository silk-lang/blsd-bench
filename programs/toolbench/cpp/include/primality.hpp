// Arithmetic for `factor` and `primes`. All numbers have to be below 2^63.
#pragma once

#include <cstdint>

namespace toolb {

std::uint64_t multiplyModulo(std::uint64_t a, std::uint64_t b, std::uint64_t m);
/// The test of Miller and Rabin, with bases that suffice for all numbers of 64 bits.
bool isPrime(std::uint64_t n);

}  // namespace toolb
