#include "toolb/deflate.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Room for n more bytes; 0 or -1. */
static int reserve(tb_bytes *b, size_t n) {
  if (b->len + n > b->cap) {
    size_t cap = b->cap ? b->cap : 4096;
    while (cap < b->len + n) cap *= 2;
    unsigned char *q = realloc(b->data, cap);
    if (!q) return -1;
    b->data = q;
    b->cap = cap;
  }
  return 0;
}

int tb_bytes_push(tb_bytes *b, const void *p, size_t n) {
  if (reserve(b, n) != 0) return -1;
  if (n) memcpy(b->data + b->len, p, n);
  b->len += n;
  return 0;
}

void tb_bytes_free(tb_bytes *b) {
  free(b->data);
  b->data = NULL;
  b->len = b->cap = 0;
}

static const unsigned short LEN_BASE[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                            31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const unsigned char LEN_EXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                            2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const unsigned short DIST_BASE[30] = {1,    2,    3,    4,    5,    7,     9,     13,    17,  25,
                                             33,   49,   65,   97,   129,  193,   257,   385,   513, 769,
                                             1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const unsigned char DIST_EXTRA[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                             6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

/* ================================================================ inflate */

typedef struct {
  const unsigned char *in;
  size_t n, pos;
  unsigned bitbuf, bitcnt;
  tb_bytes *out;
  size_t base; /* start of this stream's output */
} inflate_state;

#define MAXBITS 15

typedef struct {
  short count[MAXBITS + 1];
  short symbol[320];
} huffman;

/* Next `need` bits (LSB first), or -1 at the end of input. */
static long bits(inflate_state *s, unsigned need) {
  unsigned long val = s->bitbuf;
  while (s->bitcnt < need) {
    if (s->pos >= s->n) return -1;
    val |= (unsigned long)s->in[s->pos++] << s->bitcnt;
    s->bitcnt += 8;
  }
  s->bitbuf = (unsigned)(val >> need);
  s->bitcnt -= need;
  return (long)(val & ((1ul << need) - 1));
}

/* Builds the canonical code; returns 0 complete, > 0 incomplete, < 0
 * over-subscribed. */
static int construct(huffman *h, const short *length, int n) {
  for (int len = 0; len <= MAXBITS; len++) h->count[len] = 0;
  for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
  if (h->count[0] == n) return 0;
  int left = 1;
  for (int len = 1; len <= MAXBITS; len++) {
    left <<= 1;
    left -= h->count[len];
    if (left < 0) return left;
  }
  short offs[MAXBITS + 1];
  offs[1] = 0;
  for (int len = 1; len < MAXBITS; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
  for (int sym = 0; sym < n; sym++)
    if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (short)sym;
  return left;
}

/* zlib accepts an incomplete literal/length or distance code only when it
 * is a single code of length 1. */
static int acceptable(const huffman *h, int err) {
  if (err < 0) return 0;
  if (err == 0) return 1;
  int codes = 0, maxlen = 0;
  for (int len = 1; len <= MAXBITS; len++)
    if (h->count[len]) {
      codes += h->count[len];
      maxlen = len;
    }
  return codes == 1 && maxlen == 1;
}

/* Decodes one symbol; -1 at end of input, -2 for an unused code. */
static int decode(inflate_state *s, const huffman *h) {
  int code = 0, first = 0, index = 0;
  for (int len = 1; len <= MAXBITS; len++) {
    long b = bits(s, 1);
    if (b < 0) return -1;
    code |= (int)b;
    int count = h->count[len];
    if (code - count < first) return h->symbol[index + (code - first)];
    index += count;
    first += count;
    first <<= 1;
    code <<= 1;
  }
  return -2;
}

static int codes(inflate_state *s, const huffman *lencode, const huffman *distcode) {
  for (;;) {
    int symbol = decode(s, lencode);
    if (symbol < 0) return -1;
    if (symbol < 256) {
      unsigned char c = (unsigned char)symbol;
      if (tb_bytes_push(s->out, &c, 1) != 0) return -1;
      continue;
    }
    if (symbol == 256) return 0;
    symbol -= 257;
    if (symbol >= 29) return -1;
    long e = bits(s, LEN_EXTRA[symbol]);
    if (e < 0) return -1;
    size_t len = LEN_BASE[symbol] + (size_t)e;
    symbol = decode(s, distcode);
    if (symbol < 0 || symbol >= 30) return -1;
    e = bits(s, DIST_EXTRA[symbol]);
    if (e < 0) return -1;
    size_t dist = DIST_BASE[symbol] + (size_t)e;
    if (dist > s->out->len - s->base) return -1;
    if (reserve(s->out, len) != 0) return -1;
    unsigned char *d = s->out->data;
    size_t at = s->out->len;
    for (size_t k = 0; k < len; k++) d[at + k] = d[at + k - dist];
    s->out->len += len;
  }
}

static int stored(inflate_state *s) {
  s->bitbuf = 0;
  s->bitcnt = 0;
  if (s->n - s->pos < 4) return -1;
  unsigned len = s->in[s->pos] | (unsigned)s->in[s->pos + 1] << 8;
  unsigned nlen = s->in[s->pos + 2] | (unsigned)s->in[s->pos + 3] << 8;
  s->pos += 4;
  if (len != (~nlen & 0xffffu)) return -1;
  if (s->n - s->pos < len) return -1;
  if (tb_bytes_push(s->out, s->in + s->pos, len) != 0) return -1;
  s->pos += len;
  return 0;
}

static int fixed(inflate_state *s) {
  static huffman lencode, distcode;
  static int ready;
  if (!ready) {
    short lengths[288];
    int sym = 0;
    for (; sym < 144; sym++) lengths[sym] = 8;
    for (; sym < 256; sym++) lengths[sym] = 9;
    for (; sym < 280; sym++) lengths[sym] = 7;
    for (; sym < 288; sym++) lengths[sym] = 8;
    construct(&lencode, lengths, 288);
    for (sym = 0; sym < 30; sym++) lengths[sym] = 5;
    construct(&distcode, lengths, 30);
    ready = 1;
  }
  return codes(s, &lencode, &distcode);
}

static int dynamic(inflate_state *s) {
  static const unsigned char order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  long v;
  if ((v = bits(s, 5)) < 0) return -1;
  int nlen = (int)v + 257;
  if ((v = bits(s, 5)) < 0) return -1;
  int ndist = (int)v + 1;
  if ((v = bits(s, 4)) < 0) return -1;
  int ncode = (int)v + 4;
  if (nlen > 286 || ndist > 30) return -1;
  short lengths[320];
  int index;
  for (index = 0; index < ncode; index++) {
    if ((v = bits(s, 3)) < 0) return -1;
    lengths[order[index]] = (short)v;
  }
  for (; index < 19; index++) lengths[order[index]] = 0;
  huffman lencode, distcode;
  if (construct(&lencode, lengths, 19) != 0) return -1; /* complete code required */
  index = 0;
  while (index < nlen + ndist) {
    int symbol = decode(s, &lencode);
    if (symbol < 0) return -1;
    if (symbol < 16) {
      lengths[index++] = (short)symbol;
      continue;
    }
    short len = 0;
    long rep;
    if (symbol == 16) {
      if (index == 0) return -1;
      len = lengths[index - 1];
      if ((rep = bits(s, 2)) < 0) return -1;
      rep += 3;
    } else if (symbol == 17) {
      if ((rep = bits(s, 3)) < 0) return -1;
      rep += 3;
    } else {
      if ((rep = bits(s, 7)) < 0) return -1;
      rep += 11;
    }
    if (index + rep > nlen + ndist) return -1;
    while (rep--) lengths[index++] = len;
  }
  if (lengths[256] == 0) return -1;
  if (!acceptable(&lencode, construct(&lencode, lengths, nlen))) return -1;
  if (!acceptable(&distcode, construct(&distcode, lengths + nlen, ndist))) return -1;
  return codes(s, &lencode, &distcode);
}

int tb_inflate(const unsigned char *in, size_t n, size_t *used, tb_bytes *out) {
  inflate_state s = {in, n, 0, 0, 0, out, out->len};
  int last;
  do {
    long v = bits(&s, 1);
    if (v < 0) return -1;
    last = (int)v;
    long type = bits(&s, 2);
    if (type < 0) return -1;
    int err = type == 0 ? stored(&s) : type == 1 ? fixed(&s) : type == 2 ? dynamic(&s) : -1;
    if (err != 0) return -1;
  } while (!last);
  *used = s.pos;
  return 0;
}

/* ================================================================ deflate */

typedef struct {
  tb_bytes *out;
  uint64_t acc;
  unsigned nbits;
  int err;
} bitwriter;

static void put_bits(bitwriter *w, unsigned value, unsigned count) {
  w->acc |= (uint64_t)value << w->nbits;
  w->nbits += count;
  while (w->nbits >= 8) {
    unsigned char c = (unsigned char)(w->acc & 0xFF);
    if (tb_bytes_push(w->out, &c, 1) != 0) w->err = 1;
    w->acc >>= 8;
    w->nbits -= 8;
  }
}

/* A Huffman code, most significant bit first. */
static void put_code(bitwriter *w, unsigned code, unsigned length) {
  unsigned rev = 0;
  for (unsigned k = 0; k < length; k++) {
    rev = (rev << 1) | (code & 1);
    code >>= 1;
  }
  put_bits(w, rev, length);
}

static void fixed_lit(bitwriter *w, unsigned v) {
  if (v < 144) put_code(w, 0x30 + v, 8);
  else if (v < 256) put_code(w, 0x190 + v - 144, 9);
  else if (v < 280) put_code(w, v - 256, 7);
  else put_code(w, 0xC0 + v - 280, 8);
}

#define HASH_BITS 16
#define WINDOW 32768
#define MAX_CHAIN 128

static unsigned hash3(const unsigned char *p) {
  uint32_t v = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
  return (unsigned)((v * 2654435761u) >> (32 - HASH_BITS));
}

int tb_deflate_fixed(const unsigned char *in, size_t n, tb_bytes *out) {
  bitwriter w = {out, 0, 0, 0};
  put_bits(&w, 1, 1); /* final block */
  put_bits(&w, 1, 2); /* fixed Huffman */
  /* Chains of earlier positions per 3-byte hash, most recent first; entries
   * whose bytes differ (hash collisions) are skipped and not counted. */
  long *head = malloc(((size_t)1 << HASH_BITS) * sizeof *head);
  long *prev = malloc((n ? n : 1) * sizeof *prev);
  if (!head || !prev) {
    free(head);
    free(prev);
    return -1;
  }
  for (size_t k = 0; k < ((size_t)1 << HASH_BITS); k++) head[k] = -1;
  size_t i = 0;
#define INSERT(p)                          \
  do {                                     \
    if ((p) + 3 <= n) {                    \
      unsigned h_ = hash3(in + (p));       \
      prev[(p)] = head[h_];                \
      head[h_] = (long)(p);                \
    }                                      \
  } while (0)
  while (i < n) {
    size_t best = 0, dist = 0;
    if (n - i >= 3) {
      size_t maxlen = n - i < 258 ? n - i : 258;
      int seen = 0;
      for (long j = head[hash3(in + i)]; j >= 0; j = prev[j]) {
        size_t jj = (size_t)j;
        if (i - jj > WINDOW || seen == MAX_CHAIN) break;
        if (memcmp(in + jj, in + i, 3) != 0) continue;
        seen++;
        if (best && in[jj + best] != in[i + best]) continue;
        size_t len = 3;
        while (len < maxlen && in[jj + len] == in[i + len]) len++;
        if (len > best) {
          best = len;
          dist = i - jj;
          if (best == maxlen) break;
        }
      }
    }
    if (best >= 3) {
      unsigned k = 0;
      while (k + 1 < 29 && LEN_BASE[k + 1] <= best) k++;
      if (best == 258) k = 28;
      fixed_lit(&w, 257 + k);
      put_bits(&w, (unsigned)(best - LEN_BASE[k]), LEN_EXTRA[k]);
      unsigned d = 0;
      while (d + 1 < 30 && DIST_BASE[d + 1] <= dist) d++;
      put_code(&w, d, 5);
      put_bits(&w, (unsigned)(dist - DIST_BASE[d]), DIST_EXTRA[d]);
      for (size_t p = i; p < i + best; p++) INSERT(p);
      i += best;
    } else {
      fixed_lit(&w, in[i]);
      INSERT(i);
      i++;
    }
  }
#undef INSERT
  fixed_lit(&w, 256);
  if (w.nbits) {
    unsigned char c = (unsigned char)(w.acc & 0xFF);
    if (tb_bytes_push(out, &c, 1) != 0) w.err = 1;
  }
  free(head);
  free(prev);
  return w.err ? -1 : 0;
}
