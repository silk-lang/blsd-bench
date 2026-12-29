/* UTF-8 validation and line splitting. */
#ifndef SB_TEXT_H
#define SB_TEXT_H

#include <stddef.h>
#include "sb_buf.h"

/* Offset of the first byte of the first invalid UTF-8 sequence, or -1. */
long sb_utf8_first_invalid(const char *s, size_t n);

/* One line of a file: [start, start+len) with LF and a CR before LF removed. */
typedef struct {
    size_t start;
    size_t len;
} sb_line;

typedef struct {
    sb_line *items;
    size_t count;
} sb_lines;

void sb_split_lines(const char *data, size_t len, sb_lines *out);
void sb_lines_free(sb_lines *l);

int sb_is_ws(char c); /* space or tab */
int sb_is_blank(sb_slice s);
sb_slice sb_trim_ws(sb_slice s);
sb_slice sb_line_slice(const char *data, sb_line l);

/* A `key: value` entry (m1 front-matter syntax). 1 if valid; the value is
 * trimmed of spaces and tabs and borrows the line. */
int sb_parse_entry(sb_slice line, sb_slice *key, sb_slice *value);
/* Non-empty and every byte in a-z 0-9 _ - (page path segments, template names). */
int sb_is_name(sb_slice s);

#endif
