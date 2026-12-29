#include "toolb/codec.h"

#include <stdint.h>

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char HEX[] = "0123456789abcdef";

/* Value of a base64 alphabet byte, or -1. */
static int b64_value(unsigned char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

size_t tb_base64_encoded_len(size_t n) { return (n + 2) / 3 * 4; }

void tb_base64_encode(const unsigned char *in, size_t n, char *out) {
  size_t i = 0;
  for (; i + 3 <= n; i += 3) {
    unsigned long v = (unsigned long)in[i] << 16 | (unsigned long)in[i + 1] << 8 | in[i + 2];
    *out++ = B64[v >> 18 & 63];
    *out++ = B64[v >> 12 & 63];
    *out++ = B64[v >> 6 & 63];
    *out++ = B64[v & 63];
  }
  if (i < n) {
    unsigned long v = (unsigned long)in[i] << 16;
    if (i + 1 < n) v |= (unsigned long)in[i + 1] << 8;
    *out++ = B64[v >> 18 & 63];
    *out++ = B64[v >> 12 & 63];
    *out++ = i + 1 < n ? B64[v >> 6 & 63] : '=';
    *out++ = '=';
  }
}

size_t tb_base64_decoded_max(size_t n) { return n / 4 * 3; }

int tb_base64_decode(const char *in, size_t n, unsigned char *out, size_t *outn) {
  if (n % 4) return -1;
  size_t o = 0;
  for (size_t i = 0; i < n; i += 4) {
    int last = i + 4 == n;
    int pad = 0;
    unsigned long v = 0;
    for (size_t k = 0; k < 4; k++) {
      unsigned char c = (unsigned char)in[i + k];
      int d;
      if (c == '=') {
        /* '=' only as the last one or two bytes of the final group. */
        if (!last || k < 2) return -1;
        pad++;
        d = 0;
      } else {
        if (pad) return -1;
        d = b64_value(c);
        if (d < 0) return -1;
      }
      v = v << 6 | (unsigned long)d;
    }
    out[o++] = (unsigned char)(v >> 16);
    if (pad < 2) out[o++] = (unsigned char)(v >> 8);
    if (pad < 1) out[o++] = (unsigned char)v;
  }
  *outn = o;
  return 0;
}

static const char B32[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

static int b32_value(unsigned char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= '2' && c <= '7') return c - '2' + 26;
  return -1;
}

size_t tb_base32_encoded_len(size_t n) { return (n + 4) / 5 * 8; }

void tb_base32_encode(const unsigned char *in, size_t n, char *out) {
  /* Characters used by a final group of 1..5 bytes. */
  static const unsigned char used[6] = {0, 2, 4, 5, 7, 8};
  for (size_t i = 0; i < n; i += 5) {
    size_t k = n - i < 5 ? n - i : 5;
    uint64_t bits = 0;
    for (size_t b = 0; b < 5; b++) bits = bits << 8 | (b < k ? in[i + b] : 0);
    for (unsigned c = 0; c < 8; c++)
      *out++ = c < used[k] ? B32[bits >> (35 - 5 * c) & 31] : '=';
  }
}

size_t tb_base32_decoded_max(size_t n) { return n / 8 * 5; }

int tb_base32_decode(const char *in, size_t n, unsigned char *out, size_t *outn) {
  if (n % 8) return -1;
  size_t o = 0;
  for (size_t g = 0; g < n; g += 8) {
    size_t body = 8;
    while (body > 0 && in[g + body - 1] == '=') body--;
    size_t pad = 8 - body;
    if (pad && g + 8 != n) return -1;
    if (pad != 0 && pad != 1 && pad != 3 && pad != 4 && pad != 6) return -1;
    uint64_t bits = 0;
    for (size_t k = 0; k < body; k++) {
      int d = b32_value((unsigned char)in[g + k]);
      if (d < 0) return -1;
      bits = bits << 5 | (uint64_t)d;
    }
    unsigned nbits = 5 * (unsigned)body, nbytes = nbits / 8;
    bits >>= nbits - 8 * nbytes;
    for (unsigned k = nbytes; k > 0; k--) out[o++] = (unsigned char)(bits >> (8 * (k - 1)));
  }
  *outn = o;
  return 0;
}

size_t tb_hex_encoded_len(size_t n) { return n * 2; }

void tb_hex_encode(const unsigned char *in, size_t n, char *out) {
  for (size_t i = 0; i < n; i++) {
    *out++ = HEX[in[i] >> 4];
    *out++ = HEX[in[i] & 15];
  }
}

static int hex_value(unsigned char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

size_t tb_hex_decoded_max(size_t n) { return n / 2; }

int tb_hex_decode(const char *in, size_t n, unsigned char *out, size_t *outn) {
  if (n % 2) return -1;
  for (size_t i = 0; i < n; i += 2) {
    int hi = hex_value((unsigned char)in[i]);
    int lo = hex_value((unsigned char)in[i + 1]);
    if (hi < 0 || lo < 0) return -1;
    out[i / 2] = (unsigned char)(hi << 4 | lo);
  }
  *outn = n / 2;
  return 0;
}
