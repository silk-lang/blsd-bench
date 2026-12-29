#ifndef TOOLB_REGEX_H
#define TOOLB_REGEX_H

#include <stddef.h>

/* The basic regular expression subset of sed (spec/full.md section 7):
 * ordinary bytes, '.', bracket sets, '^' and '$' anchors, \( \) groups,
 * \1..\9 back-references, escaped literals and '*' after a single-byte node
 * or a back-reference. Matching backtracks, longest repetition first. */

typedef struct tb_regex tb_regex;

/* Compiles the n bytes at p; delim is the byte that "\D" makes literal.
 * Returns NULL when the expression is invalid (a script error). */
tb_regex *tb_regex_compile(const char *p, size_t n, int delim);

/* Number of \( \) groups. */
size_t tb_regex_groups(const tb_regex *re);

/* Leftmost match in s[0..n) starting at or after pos: returns 1 and fills
 * caps[0..2*(groups+1)) with start and end offsets (caps[0], caps[1] the
 * whole match), or 0 when there is none. */
int tb_regex_search(const tb_regex *re, const char *s, size_t n, size_t pos, size_t *caps);

void tb_regex_free(tb_regex *re);

#endif
