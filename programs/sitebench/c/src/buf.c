#include "sb_buf.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void out_of_memory(void) {
    fputs("error io - 0\n", stderr);
    exit(1);
}

void *sb_xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) out_of_memory();
    return p;
}

void *sb_xrealloc(void *p, size_t n) {
    void *q = realloc(p, n ? n : 1);
    if (!q) out_of_memory();
    return q;
}

char *sb_xstrdup(const char *s) {
    size_t n = strlen(s);
    char *c = sb_xmalloc(n + 1);
    memcpy(c, s, n + 1);
    return c;
}

void sb_buf_reserve(sb_buf *b, size_t extra) {
    size_t need = b->len + extra + 1; /* room for the NUL */
    if (need <= b->cap) return;
    size_t cap = b->cap ? b->cap : 64;
    while (cap < need) cap *= 2;
    b->data = sb_xrealloc(b->data, cap);
    b->cap = cap;
}

void sb_buf_push(sb_buf *b, const void *p, size_t n) {
    sb_buf_reserve(b, n);
    if (n) memcpy(b->data + b->len, p, n);
    b->len += n;
    b->data[b->len] = '\0';
}

void sb_buf_byte(sb_buf *b, char c) {
    sb_buf_reserve(b, 1);
    b->data[b->len++] = c;
    b->data[b->len] = '\0';
}

void sb_buf_str(sb_buf *b, const char *s) { sb_buf_push(b, s, strlen(s)); }

void sb_buf_slice(sb_buf *b, sb_slice s) { sb_buf_push(b, s.ptr, s.len); }

void sb_buf_uint(sb_buf *b, unsigned long long v) {
    char tmp[24];
    size_t i = sizeof tmp;
    do {
        tmp[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    sb_buf_push(b, tmp + i, sizeof tmp - i);
}

void sb_buf_clear(sb_buf *b) {
    b->len = 0;
    if (b->data) b->data[0] = '\0';
}

void sb_buf_free(sb_buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = b->cap = 0;
}

char *sb_buf_take(sb_buf *b, size_t *len_out) {
    sb_buf_reserve(b, 0);
    b->data[b->len] = '\0';
    char *p = b->data;
    if (len_out) *len_out = b->len;
    b->data = NULL;
    b->len = b->cap = 0;
    return p;
}

void sb_buf_int(sb_buf *b, long long v) {
    if (v < 0) {
        sb_buf_byte(b, '-');
        sb_buf_uint(b, (unsigned long long)(-(v + 1)) + 1u);
    } else {
        sb_buf_uint(b, (unsigned long long)v);
    }
}

sb_slice sb_buf_view(const sb_buf *b) { return sb_slice_of(b->data ? b->data : "", b->len); }

sb_slice sb_slice_of(const char *p, size_t n) {
    sb_slice s;
    s.ptr = p;
    s.len = n;
    return s;
}

sb_slice sb_cstr(const char *s) { return sb_slice_of(s, strlen(s)); }

int sb_slice_eq(sb_slice a, const char *lit) {
    size_t n = strlen(lit);
    return a.len == n && (n == 0 || memcmp(a.ptr, lit, n) == 0);
}

int sb_slice_same(sb_slice a, sb_slice b) { return a.len == b.len && (a.len == 0 || memcmp(a.ptr, b.ptr, a.len) == 0); }

int sb_slice_cmp(sb_slice a, sb_slice b) {
    size_t n = a.len < b.len ? a.len : b.len;
    int c = n ? memcmp(a.ptr, b.ptr, n) : 0; /* memcmp compares as unsigned char */
    if (c != 0) return c;
    return a.len < b.len ? -1 : (a.len > b.len ? 1 : 0);
}

int sb_slice_starts(sb_slice a, const char *lit) {
    size_t n = strlen(lit);
    return a.len >= n && memcmp(a.ptr, lit, n) == 0;
}

int sb_slice_ends(sb_slice a, const char *lit) {
    size_t n = strlen(lit);
    return a.len >= n && memcmp(a.ptr + a.len - n, lit, n) == 0;
}

/* ---------------------------------------------------------------- arena */

#define SB_ALIGN 16u

struct sb_chunk {
    sb_chunk *next;
    size_t used;
    size_t cap;
};

static size_t round_up(size_t n) { return (n + SB_ALIGN - 1) & ~(size_t)(SB_ALIGN - 1); }

void *sb_arena_alloc(sb_arena *a, size_t n) {
    size_t hdr = round_up(sizeof(sb_chunk));
    n = round_up(n ? n : 1);
    sb_chunk *c = a->head;
    if (!c || c->cap - c->used < n) {
        size_t size = a->next_size ? a->next_size : 4096;
        if (a->next_size < (size_t)1 << 20) a->next_size = size * 2;
        if (size < n) size = n;
        c = sb_xmalloc(hdr + size);
        c->used = 0;
        c->cap = size;
        c->next = a->head;
        a->head = c;
    }
    void *p = (char *)c + hdr + c->used;
    c->used += n;
    return p;
}

char *sb_arena_dup(sb_arena *a, const void *p, size_t n) {
    char *d = sb_arena_alloc(a, n + 1);
    if (n) memcpy(d, p, n);
    d[n] = '\0';
    return d;
}

sb_slice sb_arena_slice(sb_arena *a, sb_slice s) { return sb_slice_of(sb_arena_dup(a, s.ptr, s.len), s.len); }

void sb_arena_free(sb_arena *a) {
    sb_chunk *c = a->head;
    while (c) {
        sb_chunk *n = c->next;
        free(c);
        c = n;
    }
    a->head = NULL;
    a->next_size = 0;
}
