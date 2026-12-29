/* Growable byte buffers, byte slices, arenas and checked allocation. */
#ifndef SB_BUF_H
#define SB_BUF_H

#include <stddef.h>

/* A borrowed run of bytes (not NUL-terminated). */
typedef struct {
    const char *ptr;
    size_t len;
} sb_slice;

/* An owned, growable run of bytes. `data` is kept NUL-terminated whenever
 * it is non-NULL so it can be passed to libc path functions. */
typedef struct {
    char *data;
    size_t len;
    size_t cap;
} sb_buf;

void *sb_xmalloc(size_t n);
void *sb_xrealloc(void *p, size_t n);
char *sb_xstrdup(const char *s);

/* Grow a typed array `ptr` holding `count` of `cap` elements so one more fits. */
#define SB_GROW(ptr, count, cap)                                                                         \
    do {                                                                                                 \
        if ((count) == (cap)) {                                                                          \
            (cap) = (cap) ? (cap) * 2 : 8;                                                               \
            (ptr) = sb_xrealloc((ptr), (cap) * sizeof *(ptr));                                           \
        }                                                                                                \
    } while (0)

void sb_buf_reserve(sb_buf *b, size_t extra);
void sb_buf_push(sb_buf *b, const void *p, size_t n);
void sb_buf_byte(sb_buf *b, char c);
void sb_buf_str(sb_buf *b, const char *s);
void sb_buf_slice(sb_buf *b, sb_slice s);
void sb_buf_uint(sb_buf *b, unsigned long long v);
void sb_buf_int(sb_buf *b, long long v);
void sb_buf_clear(sb_buf *b);
void sb_buf_free(sb_buf *b);
/* Hand the bytes over to the caller (NUL-terminated, never NULL). */
char *sb_buf_take(sb_buf *b, size_t *len_out);
sb_slice sb_buf_view(const sb_buf *b);

sb_slice sb_slice_of(const char *p, size_t n);
sb_slice sb_cstr(const char *s);
int sb_slice_eq(sb_slice a, const char *lit);
int sb_slice_same(sb_slice a, sb_slice b);
int sb_slice_cmp(sb_slice a, sb_slice b); /* unsigned bytewise */
int sb_slice_starts(sb_slice a, const char *lit);
int sb_slice_ends(sb_slice a, const char *lit);

/* Bump allocator: everything is released at once by sb_arena_free. */
typedef struct sb_chunk sb_chunk;
typedef struct {
    sb_chunk *head;
    size_t next_size;
} sb_arena;

void *sb_arena_alloc(sb_arena *a, size_t n);
/* Copy n bytes plus a NUL terminator. */
char *sb_arena_dup(sb_arena *a, const void *p, size_t n);
sb_slice sb_arena_slice(sb_arena *a, sb_slice s);
void sb_arena_free(sb_arena *a);

#endif
