#include "sb_text.h"

#include <stdlib.h>
#include <string.h>

long sb_utf8_first_invalid(const char *str, size_t n) {
    const unsigned char *s = (const unsigned char *)str;
    size_t i = 0;
    while (i < n) {
        unsigned c = s[i];
        if (c < 0x80) {
            i++;
            continue;
        }
        size_t need;
        unsigned lo = 0x80, hi = 0xBF; /* allowed range of the second byte */
        if (c >= 0xC2 && c <= 0xDF) {
            need = 1;
        } else if (c == 0xE0) {
            need = 2;
            lo = 0xA0; /* no overlong forms */
        } else if (c >= 0xE1 && c <= 0xEC) {
            need = 2;
        } else if (c == 0xED) {
            need = 2;
            hi = 0x9F; /* no surrogates */
        } else if (c == 0xEE || c == 0xEF) {
            need = 2;
        } else if (c == 0xF0) {
            need = 3;
            lo = 0x90;
        } else if (c >= 0xF1 && c <= 0xF3) {
            need = 3;
        } else if (c == 0xF4) {
            need = 3;
            hi = 0x8F; /* nothing above U+10FFFF */
        } else {
            return (long)i;
        }
        if (i + need >= n) return (long)i;
        if (s[i + 1] < lo || s[i + 1] > hi) return (long)i;
        for (size_t k = 2; k <= need; k++)
            if (s[i + k] < 0x80 || s[i + k] > 0xBF) return (long)i;
        i += need + 1;
    }
    return -1;
}

void sb_split_lines(const char *data, size_t len, sb_lines *out) {
    size_t cap = 16;
    out->items = sb_xmalloc(cap * sizeof *out->items);
    out->count = 0;
    size_t pos = 0;
    while (pos < len) {
        const char *nl = memchr(data + pos, '\n', len - pos);
        size_t end = nl ? (size_t)(nl - data) : len;
        size_t line_len = end - pos;
        if (nl && line_len > 0 && data[end - 1] == '\r') line_len--;
        if (out->count == cap) {
            cap *= 2;
            out->items = sb_xrealloc(out->items, cap * sizeof *out->items);
        }
        out->items[out->count].start = pos;
        out->items[out->count].len = line_len;
        out->count++;
        pos = nl ? end + 1 : len;
    }
}

void sb_lines_free(sb_lines *l) {
    free(l->items);
    l->items = NULL;
    l->count = 0;
}

int sb_is_ws(char c) { return c == ' ' || c == '\t'; }

sb_slice sb_trim_ws(sb_slice s) {
    while (s.len > 0 && sb_is_ws(s.ptr[0])) {
        s.ptr++;
        s.len--;
    }
    while (s.len > 0 && sb_is_ws(s.ptr[s.len - 1])) s.len--;
    return s;
}

int sb_is_blank(sb_slice s) { return sb_trim_ws(s).len == 0; }

sb_slice sb_line_slice(const char *data, sb_line l) { return sb_slice_of(l.len ? data + l.start : "", l.len); }

static int is_key_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '-';
}

int sb_parse_entry(sb_slice line, sb_slice *key, sb_slice *value) {
    const char *colon = line.len ? memchr(line.ptr, ':', line.len) : NULL;
    if (!colon || colon == line.ptr) return 0;
    size_t klen = (size_t)(colon - line.ptr);
    for (size_t k = 0; k < klen; k++)
        if (!is_key_char(line.ptr[k])) return 0;
    sb_slice rest = sb_slice_of(colon + 1, line.len - klen - 1);
    if (rest.len > 0 && !sb_is_ws(rest.ptr[0])) return 0;
    *key = sb_slice_of(line.ptr, klen);
    *value = sb_trim_ws(rest);
    return 1;
}

int sb_is_name(sb_slice s) {
    if (s.len == 0) return 0;
    for (size_t i = 0; i < s.len; i++) {
        char c = s.ptr[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}
