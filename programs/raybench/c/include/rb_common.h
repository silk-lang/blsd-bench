/* Common definitions for the C port of rayb (spec m1.1).
 * Every translation unit includes this header first, so FP contraction is
 * disabled for the whole TU: the contract forbids fused multiply-add. */
#ifndef RB_COMMON_H
#define RB_COMMON_H

#pragma STDC FP_CONTRACT OFF

#include <stddef.h>
#include <stdint.h>

#define RB_EXIT_OK 0
#define RB_EXIT_USAGE 2
#define RB_EXIT_PARSE 3
#define RB_EXIT_IO 4

#endif
