/* Deterministic sampling (spec m3.1 "Sampling"): unsigned 64-bit,
 * wrapping arithmetic. */
#ifndef RB_SAMPLING_H
#define RB_SAMPLING_H

#include "rb_common.h"

uint64_t rb_mix64(uint64_t z);
uint64_t rb_rand_u64(uint64_t seed, uint64_t pixel, uint64_t sample, uint64_t dim);
double rb_rand01(uint64_t seed, uint64_t pixel, uint64_t sample, uint64_t dim);

#endif
