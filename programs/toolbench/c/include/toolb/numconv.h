#ifndef TOOLB_NUMCONV_H
#define TOOLB_NUMCONV_H
#include <stddef.h>
#include <stdint.h>

/* A count: 1 to 18 ASCII digits. Returns 0 and stores the value, or -1. */
int tb_parse_count(const char *s, int64_t *out);
/* An integer: optional '-' and 1 to 18 ASCII digits. 0 and the value, or -1. */
int tb_parse_int(const char *s, int64_t *out);
/* Digits of v in base 2..16 (lowercase, or uppercase if upper) into buf
 * (at least 65 bytes); returns the length. */
size_t tb_format_base(uint64_t v, unsigned base, int upper, char *buf);
/* Signed decimal of v into buf (at least 21 bytes); returns the length. */
size_t tb_format_i64(int64_t v, char *buf);
/* Decimal digits of v into buf (at least 21 bytes); returns the length. */
size_t tb_format_u64(uint64_t v, char *buf);

/* A size (spec/full.md section 1): a count optionally followed by K, M or G
 * (powers of 1024), below 2^63. 0 and the value, or -1. */
int tb_parse_size(const char *s, int64_t *out);

#endif
