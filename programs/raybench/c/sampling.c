#include "rb_common.h"

#include "rb_sampling.h"

uint64_t rb_mix64(uint64_t z)
{
    z = (z ^ (z >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)) * UINT64_C(0x94d049bb133111eb);
    return z ^ (z >> 31);
}

uint64_t rb_rand_u64(uint64_t seed, uint64_t pixel, uint64_t sample, uint64_t dim)
{
    uint64_t h = rb_mix64(seed + UINT64_C(0x9e3779b97f4a7c15));
    h = rb_mix64(h ^ pixel);
    return rb_mix64(h ^ ((sample << 8) | dim));
}

double rb_rand01(uint64_t seed, uint64_t pixel, uint64_t sample, uint64_t dim)
{
    /* The 53-bit value converts exactly; the scale is 2^-53, exact. */
    return (double)(rb_rand_u64(seed, pixel, sample, dim) >> 11) * (1.0 / 9007199254740992.0);
}
