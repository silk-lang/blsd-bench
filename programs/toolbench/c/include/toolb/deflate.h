#ifndef TOOLB_DEFLATE_H
#define TOOLB_DEFLATE_H
#include <stddef.h>

/* RFC 1951 raw deflate streams. */

/* A growable byte buffer owned by this library (malloc/realloc). */
typedef struct {
  unsigned char *data;
  size_t len, cap;
} tb_bytes;

/* 0, or -1 when memory runs out. */
int tb_bytes_push(tb_bytes *b, const void *p, size_t n);
void tb_bytes_free(tb_bytes *b);

/* Decodes one raw deflate stream from in[0..n) (stored, fixed and dynamic
 * blocks, with zlib's validity rules) and appends the data to out. On
 * success returns 0 and sets *used to the bytes consumed up to the end of
 * the final block; -1 for invalid or truncated input. Back-references reach
 * only data produced by this call. */
int tb_inflate(const unsigned char *in, size_t n, size_t *used, tb_bytes *out);

/* Appends one final fixed-Huffman block holding the LZ77 sequence of
 * spec/full.md (gzip). 0, or -1 when memory runs out. */
int tb_deflate_fixed(const unsigned char *in, size_t n, tb_bytes *out);

#endif
