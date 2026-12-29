#include "toolb/digest.h"

#include <string.h>

static uint32_t crc_table[256];
static int crc_ready;

static void crc_init_table(void) {
  for (uint32_t i = 0; i < 256; i++) {
    uint32_t c = i << 24;
    for (int k = 0; k < 8; k++) c = (c & 0x80000000u) ? (c << 1) ^ 0x04C11DB7u : c << 1;
    crc_table[i] = c;
  }
  crc_ready = 1;
}

static uint32_t crc_byte(uint32_t crc, unsigned char b) {
  return (crc << 8) ^ crc_table[(crc >> 24) ^ b];
}

void tb_cksum_init(tb_cksum_ctx *c) {
  if (!crc_ready) crc_init_table();
  c->crc = 0;
  c->len = 0;
}

void tb_cksum_update(tb_cksum_ctx *c, const void *p, size_t n) {
  const unsigned char *b = p;
  uint32_t crc = c->crc;
  for (size_t i = 0; i < n; i++) crc = crc_byte(crc, b[i]);
  c->crc = crc;
  c->len += n;
}

uint32_t tb_cksum_final(const tb_cksum_ctx *c) {
  uint32_t crc = c->crc;
  for (uint64_t n = c->len; n; n >>= 8) crc = crc_byte(crc, (unsigned char)(n & 0xFF));
  return ~crc;
}

/* ---------------------------------------------------------------- CRC-32 */

static uint32_t crc32_table[256];
static int crc32_ready;

uint32_t tb_crc32_update(uint32_t crc, const void *p, size_t n) {
  if (!crc32_ready) {
    for (uint32_t i = 0; i < 256; i++) {
      uint32_t c = i;
      for (int k = 0; k < 8; k++) c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
      crc32_table[i] = c;
    }
    crc32_ready = 1;
  }
  const unsigned char *b = p;
  crc = ~crc;
  for (size_t i = 0; i < n; i++) crc = crc32_table[(crc ^ b[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

/* ---------------------------------------------------------------- sums */

uint32_t tb_bsd_sum_update(uint32_t c, const void *p, size_t n) {
  const unsigned char *b = p;
  for (size_t i = 0; i < n; i++) {
    c = (c >> 1) + ((c & 1) << 15);
    c = (c + b[i]) & 0xFFFF;
  }
  return c;
}

uint32_t tb_sysv_sum_update(uint32_t s, const void *p, size_t n) {
  const unsigned char *b = p;
  for (size_t i = 0; i < n; i++) s += b[i];
  return s;
}

uint32_t tb_sysv_final(uint32_t s) {
  uint32_t r = (s & 0xFFFF) + (s >> 16);
  return (r & 0xFFFF) + (r >> 16);
}

/* ---------------------------------------------------------------- helpers */

static uint32_t rol32(uint32_t x, unsigned k) { return (x << k) | (x >> (32 - k)); }
static uint32_t ror32(uint32_t x, unsigned k) { return (x >> k) | (x << (32 - k)); }
static uint64_t ror64(uint64_t x, unsigned k) { return (x >> k) | (x << (64 - k)); }

static uint32_t le32(const unsigned char *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint32_t be32(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}
static uint64_t le64(const unsigned char *p) { return (uint64_t)le32(p) | (uint64_t)le32(p + 4) << 32; }
static uint64_t be64(const unsigned char *p) { return (uint64_t)be32(p) << 32 | (uint64_t)be32(p + 4); }

static void put_le32(unsigned char *p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i));
}
static void put_be32(unsigned char *p, uint32_t v) {
  for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (24 - 8 * i));
}
static void put_le64(unsigned char *p, uint64_t v) {
  for (int i = 0; i < 8; i++) p[i] = (unsigned char)(v >> (8 * i));
}
static void put_be64(unsigned char *p, uint64_t v) {
  for (int i = 0; i < 8; i++) p[i] = (unsigned char)(v >> (56 - 8 * i));
}

/* Feeds bytes through a block buffer, calling block() for each full one. */
static void feed(unsigned char *buf, size_t bsize, size_t *fill, const unsigned char *p, size_t n,
                 void (*block)(void *, const unsigned char *), void *st) {
  if (*fill) {
    size_t k = bsize - *fill < n ? bsize - *fill : n;
    memcpy(buf + *fill, p, k);
    *fill += k;
    p += k;
    n -= k;
    if (*fill < bsize) return;
    block(st, buf);
    *fill = 0;
  }
  for (; n >= bsize; p += bsize, n -= bsize) block(st, p);
  if (n) memcpy(buf, p, n);
  *fill = n;
}

/* MD-style padding: 0x80, zeros, then the bit length in lenbytes bytes. */
static void md_pad(unsigned char *buf, size_t bsize, size_t fill, size_t lenbytes, uint64_t bits, int big,
                   void (*block)(void *, const unsigned char *), void *st) {
  buf[fill++] = 0x80;
  if (fill > bsize - lenbytes) {
    memset(buf + fill, 0, bsize - fill);
    block(st, buf);
    fill = 0;
  }
  memset(buf + fill, 0, bsize - fill);
  if (big) put_be64(buf + bsize - 8, bits);
  else put_le64(buf + bsize - 8, bits);
  block(st, buf);
}

/* ---------------------------------------------------------------- MD5 */

static const uint32_t MD5_K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
static const unsigned char MD5_R[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                        5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

static void md5_block(void *st, const unsigned char *p) {
  uint32_t *h = st, m[16];
  for (int i = 0; i < 16; i++) m[i] = le32(p + 4 * i);
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
  for (unsigned i = 0; i < 64; i++) {
    uint32_t f;
    unsigned g;
    if (i < 16) {
      f = (b & c) | (~b & d);
      g = i;
    } else if (i < 32) {
      f = (d & b) | (~d & c);
      g = (5 * i + 1) % 16;
    } else if (i < 48) {
      f = b ^ c ^ d;
      g = (3 * i + 5) % 16;
    } else {
      f = c ^ (b | ~d);
      g = (7 * i) % 16;
    }
    uint32_t t = d;
    d = c;
    c = b;
    b = b + rol32(a + f + MD5_K[i] + m[g], MD5_R[i]);
    a = t;
  }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
}

static void md5_init(tb_hash_ctx *c) {
  static const uint32_t iv[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  memcpy(c->md.h, iv, sizeof iv);
  c->md.len = 0;
  c->md.fill = 0;
}

static void md5_update(tb_hash_ctx *c, const void *p, size_t n) {
  c->md.len += n;
  feed(c->md.buf, 64, &c->md.fill, p, n, md5_block, c->md.h);
}

static void md5_final(tb_hash_ctx *c, unsigned char *out) {
  md_pad(c->md.buf, 64, c->md.fill, 8, c->md.len * 8, 0, md5_block, c->md.h);
  for (int i = 0; i < 4; i++) put_le32(out + 4 * i, c->md.h[i]);
}

const tb_hash_alg tb_hash_md5 = {"MD5", 16, md5_init, md5_update, md5_final};

/* ---------------------------------------------------------------- SHA-1 */

static void sha1_block(void *st, const unsigned char *p) {
  uint32_t *h = st, w[80];
  for (int i = 0; i < 16; i++) w[i] = be32(p + 4 * i);
  for (int i = 16; i < 80; i++) w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
  for (int i = 0; i < 80; i++) {
    uint32_t f, k;
    if (i < 20) {
      f = (b & c) | (~b & d);
      k = 0x5A827999;
    } else if (i < 40) {
      f = b ^ c ^ d;
      k = 0x6ED9EBA1;
    } else if (i < 60) {
      f = (b & c) | (b & d) | (c & d);
      k = 0x8F1BBCDC;
    } else {
      f = b ^ c ^ d;
      k = 0xCA62C1D6;
    }
    uint32_t t = rol32(a, 5) + f + e + k + w[i];
    e = d;
    d = c;
    c = rol32(b, 30);
    b = a;
    a = t;
  }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
  h[4] += e;
}

static void sha1_init(tb_hash_ctx *c) {
  static const uint32_t iv[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  memcpy(c->md.h, iv, sizeof iv);
  c->md.len = 0;
  c->md.fill = 0;
}

static void sha1_update(tb_hash_ctx *c, const void *p, size_t n) {
  c->md.len += n;
  feed(c->md.buf, 64, &c->md.fill, p, n, sha1_block, c->md.h);
}

static void sha1_final(tb_hash_ctx *c, unsigned char *out) {
  md_pad(c->md.buf, 64, c->md.fill, 8, c->md.len * 8, 1, sha1_block, c->md.h);
  for (int i = 0; i < 5; i++) put_be32(out + 4 * i, c->md.h[i]);
}

const tb_hash_alg tb_hash_sha1 = {"SHA1", 20, sha1_init, sha1_update, sha1_final};

/* ---------------------------------------------------------------- SHA-256 */

static const uint32_t K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static void sha256_block(void *st, const unsigned char *p) {
  uint32_t *h = st, w[64];
  for (int i = 0; i < 16; i++) w[i] = be32(p + 4 * i);
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = ror32(w[i - 15], 7) ^ ror32(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = ror32(w[i - 2], 17) ^ ror32(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t v[8];
  memcpy(v, h, sizeof v);
  for (int i = 0; i < 64; i++) {
    uint32_t S1 = ror32(v[4], 6) ^ ror32(v[4], 11) ^ ror32(v[4], 25);
    uint32_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
    uint32_t t1 = v[7] + S1 + ch + K256[i] + w[i];
    uint32_t S0 = ror32(v[0], 2) ^ ror32(v[0], 13) ^ ror32(v[0], 22);
    uint32_t mj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
    uint32_t t2 = S0 + mj;
    memmove(v + 1, v, 7 * sizeof v[0]);
    v[4] += t1;
    v[0] = t1 + t2;
  }
  for (int i = 0; i < 8; i++) h[i] += v[i];
}

static void sha256_init(tb_hash_ctx *c) {
  static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memcpy(c->sha256.h, iv, sizeof iv);
  c->sha256.len = 0;
  c->sha256.fill = 0;
}

static void sha256_update(tb_hash_ctx *c, const void *p, size_t n) {
  c->sha256.len += n;
  feed(c->sha256.buf, 64, &c->sha256.fill, p, n, sha256_block, c->sha256.h);
}

static void sha256_final(tb_hash_ctx *c, unsigned char *out) {
  md_pad(c->sha256.buf, 64, c->sha256.fill, 8, c->sha256.len * 8, 1, sha256_block, c->sha256.h);
  for (int i = 0; i < 8; i++) put_be32(out + 4 * i, c->sha256.h[i]);
}

const tb_hash_alg tb_hash_sha256 = {"SHA256", 32, sha256_init, sha256_update, sha256_final};

/* ---------------------------------------------------------------- SHA-512 */

static const uint64_t K512[80] = {
    0x428a2f98d728ae22u, 0x7137449123ef65cdu, 0xb5c0fbcfec4d3b2fu, 0xe9b5dba58189dbbcu, 0x3956c25bf348b538u,
    0x59f111f1b605d019u, 0x923f82a4af194f9bu, 0xab1c5ed5da6d8118u, 0xd807aa98a3030242u, 0x12835b0145706fbeu,
    0x243185be4ee4b28cu, 0x550c7dc3d5ffb4e2u, 0x72be5d74f27b896fu, 0x80deb1fe3b1696b1u, 0x9bdc06a725c71235u,
    0xc19bf174cf692694u, 0xe49b69c19ef14ad2u, 0xefbe4786384f25e3u, 0x0fc19dc68b8cd5b5u, 0x240ca1cc77ac9c65u,
    0x2de92c6f592b0275u, 0x4a7484aa6ea6e483u, 0x5cb0a9dcbd41fbd4u, 0x76f988da831153b5u, 0x983e5152ee66dfabu,
    0xa831c66d2db43210u, 0xb00327c898fb213fu, 0xbf597fc7beef0ee4u, 0xc6e00bf33da88fc2u, 0xd5a79147930aa725u,
    0x06ca6351e003826fu, 0x142929670a0e6e70u, 0x27b70a8546d22ffcu, 0x2e1b21385c26c926u, 0x4d2c6dfc5ac42aedu,
    0x53380d139d95b3dfu, 0x650a73548baf63deu, 0x766a0abb3c77b2a8u, 0x81c2c92e47edaee6u, 0x92722c851482353bu,
    0xa2bfe8a14cf10364u, 0xa81a664bbc423001u, 0xc24b8b70d0f89791u, 0xc76c51a30654be30u, 0xd192e819d6ef5218u,
    0xd69906245565a910u, 0xf40e35855771202au, 0x106aa07032bbd1b8u, 0x19a4c116b8d2d0c8u, 0x1e376c085141ab53u,
    0x2748774cdf8eeb99u, 0x34b0bcb5e19b48a8u, 0x391c0cb3c5c95a63u, 0x4ed8aa4ae3418acbu, 0x5b9cca4f7763e373u,
    0x682e6ff3d6b2b8a3u, 0x748f82ee5defb2fcu, 0x78a5636f43172f60u, 0x84c87814a1f0ab72u, 0x8cc702081a6439ecu,
    0x90befffa23631e28u, 0xa4506cebde82bde9u, 0xbef9a3f7b2c67915u, 0xc67178f2e372532bu, 0xca273eceea26619cu,
    0xd186b8c721c0c207u, 0xeada7dd6cde0eb1eu, 0xf57d4f7fee6ed178u, 0x06f067aa72176fbau, 0x0a637dc5a2c898a6u,
    0x113f9804bef90daeu, 0x1b710b35131c471bu, 0x28db77f523047d84u, 0x32caab7b40c72493u, 0x3c9ebe0a15c9bebcu,
    0x431d67c49c100d4cu, 0x4cc5d4becb3e42b6u, 0x597f299cfc657e2au, 0x5fcb6fab3ad6faecu, 0x6c44198c4a475817u};

static void sha512_block(void *st, const unsigned char *p) {
  uint64_t *h = st, w[80];
  for (int i = 0; i < 16; i++) w[i] = be64(p + 8 * i);
  for (int i = 16; i < 80; i++) {
    uint64_t s0 = ror64(w[i - 15], 1) ^ ror64(w[i - 15], 8) ^ (w[i - 15] >> 7);
    uint64_t s1 = ror64(w[i - 2], 19) ^ ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint64_t v[8];
  memcpy(v, h, sizeof v);
  for (int i = 0; i < 80; i++) {
    uint64_t S1 = ror64(v[4], 14) ^ ror64(v[4], 18) ^ ror64(v[4], 41);
    uint64_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
    uint64_t t1 = v[7] + S1 + ch + K512[i] + w[i];
    uint64_t S0 = ror64(v[0], 28) ^ ror64(v[0], 34) ^ ror64(v[0], 39);
    uint64_t mj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
    memmove(v + 1, v, 7 * sizeof v[0]);
    v[4] += t1;
    v[0] = t1 + S0 + mj;
  }
  for (int i = 0; i < 8; i++) h[i] += v[i];
}

static void sha512_init(tb_hash_ctx *c) {
  static const uint64_t iv[8] = {0x6a09e667f3bcc908u, 0xbb67ae8584caa73bu, 0x3c6ef372fe94f82bu,
                                 0xa54ff53a5f1d36f1u, 0x510e527fade682d1u, 0x9b05688c2b3e6c1fu,
                                 0x1f83d9abfb41bd6bu, 0x5be0cd19137e2179u};
  memcpy(c->sha512.h, iv, sizeof iv);
  c->sha512.len = 0;
  c->sha512.fill = 0;
}

static void sha512_update(tb_hash_ctx *c, const void *p, size_t n) {
  c->sha512.len += n;
  feed(c->sha512.buf, 128, &c->sha512.fill, p, n, sha512_block, c->sha512.h);
}

static void sha512_final(tb_hash_ctx *c, unsigned char *out) {
  /* 128-bit length field: the high 8 bytes are zero for these inputs. */
  md_pad(c->sha512.buf, 128, c->sha512.fill, 16, c->sha512.len * 8, 1, sha512_block, c->sha512.h);
  for (int i = 0; i < 8; i++) put_be64(out + 8 * i, c->sha512.h[i]);
}

const tb_hash_alg tb_hash_sha512 = {"SHA512", 64, sha512_init, sha512_update, sha512_final};

/* ---------------------------------------------------------------- BLAKE2b */

static const uint64_t B2_IV[8] = {0x6a09e667f3bcc908u, 0xbb67ae8584caa73bu, 0x3c6ef372fe94f82bu,
                                  0xa54ff53a5f1d36f1u, 0x510e527fade682d1u, 0x9b05688c2b3e6c1fu,
                                  0x1f83d9abfb41bd6bu, 0x5be0cd19137e2179u};
static const unsigned char B2_SIGMA[12][16] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
    {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4}, {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
    {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13}, {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
    {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11}, {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
    {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5}, {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15}, {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3}};

static void b2_compress(tb_blake2b_ctx *c, const unsigned char *block, int last) {
  uint64_t v[16], m[16];
  for (int i = 0; i < 16; i++) m[i] = le64(block + 8 * i);
  for (int i = 0; i < 8; i++) {
    v[i] = c->h[i];
    v[i + 8] = B2_IV[i];
  }
  v[12] ^= c->t; /* the high counter word stays 0 */
  if (last) v[14] = ~v[14];
  for (int r = 0; r < 12; r++) {
    const unsigned char *s = B2_SIGMA[r];
    static const unsigned char idx[8][4] = {{0, 4, 8, 12}, {1, 5, 9, 13}, {2, 6, 10, 14}, {3, 7, 11, 15},
                                            {0, 5, 10, 15}, {1, 6, 11, 12}, {2, 7, 8, 13}, {3, 4, 9, 14}};
    for (int g = 0; g < 8; g++) {
      int a = idx[g][0], b = idx[g][1], cc = idx[g][2], d = idx[g][3];
      uint64_t x = m[s[2 * g]], y = m[s[2 * g + 1]];
      v[a] = v[a] + v[b] + x;
      v[d] = ror64(v[d] ^ v[a], 32);
      v[cc] = v[cc] + v[d];
      v[b] = ror64(v[b] ^ v[cc], 24);
      v[a] = v[a] + v[b] + y;
      v[d] = ror64(v[d] ^ v[a], 16);
      v[cc] = v[cc] + v[d];
      v[b] = ror64(v[b] ^ v[cc], 63);
    }
  }
  for (int i = 0; i < 8; i++) c->h[i] ^= v[i] ^ v[i + 8];
}

static void b2_init(tb_hash_ctx *hc) {
  tb_blake2b_ctx *c = &hc->blake2b;
  memcpy(c->h, B2_IV, sizeof B2_IV);
  c->h[0] ^= 0x01010000u ^ 64u; /* digest length 64, no key */
  c->t = 0;
  c->fill = 0;
}

static void b2_update(tb_hash_ctx *hc, const void *p, size_t n) {
  tb_blake2b_ctx *c = &hc->blake2b;
  const unsigned char *b = p;
  while (n > 0) {
    /* The final block is compressed by b2_final, so a full buffer is
     * compressed only once more input follows. */
    if (c->fill == 128) {
      c->t += 128;
      b2_compress(c, c->buf, 0);
      c->fill = 0;
    }
    size_t k = 128 - c->fill < n ? 128 - c->fill : n;
    memcpy(c->buf + c->fill, b, k);
    c->fill += k;
    b += k;
    n -= k;
  }
}

static void b2_final(tb_hash_ctx *hc, unsigned char *out) {
  tb_blake2b_ctx *c = &hc->blake2b;
  c->t += c->fill;
  memset(c->buf + c->fill, 0, 128 - c->fill);
  b2_compress(c, c->buf, 1);
  for (int i = 0; i < 8; i++) put_le64(out + 8 * i, c->h[i]);
}

const tb_hash_alg tb_hash_blake2b = {"BLAKE2b", 64, b2_init, b2_update, b2_final};
