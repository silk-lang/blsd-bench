/* iconv -f FROM -t TO [FILE] (spec/full.md section 5) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

enum { E_UTF8, E_ASCII, E_LATIN1, E_U16LE, E_U16BE, E_U32LE, E_U32BE };

static const struct {
  const char *name;
  int enc;
} NAMES[] = {
    {"UTF-8", E_UTF8},       {"UTF8", E_UTF8},         {"ASCII", E_ASCII},       {"US-ASCII", E_ASCII},
    {"LATIN1", E_LATIN1},    {"ISO-8859-1", E_LATIN1}, {"ISO8859-1", E_LATIN1},  {"UTF-16LE", E_U16LE},
    {"UTF-16BE", E_U16BE},   {"UTF-32LE", E_U32LE},    {"UTF-32BE", E_U32BE},
};

static int lookup(const char *s) {
  for (size_t i = 0; i < sizeof NAMES / sizeof NAMES[0]; i++) {
    const char *a = NAMES[i].name, *b = s;
    while (*a && *b) {
      int c = (unsigned char)*b;
      if (c >= 'a' && c <= 'z') c -= 32;
      if (c != *a) break;
      a++;
      b++;
    }
    if (!*a && !*b) return NAMES[i].enc;
  }
  return -1;
}

/* Decodes d[0..n) into code points (*cps, *count); 0 or -1. */
static int decode(int enc, const unsigned char *d, size_t n, uint32_t **cps, size_t *count) {
  uint32_t *out = tb_xrealloc(NULL, (n + 1) * sizeof *out);
  size_t k = 0, i = 0;
  *cps = out;
  switch (enc) {
  case E_ASCII:
  case E_LATIN1:
    for (; i < n; i++) {
      if (enc == E_ASCII && d[i] > 0x7f) return -1;
      out[k++] = d[i];
    }
    break;
  case E_UTF8:
    while (i < n) {
      uint32_t c = d[i];
      if (c < 0x80) {
        out[k++] = c;
        i++;
        continue;
      }
      size_t len;
      uint32_t min;
      if (c >= 0xc2 && c <= 0xdf) {
        len = 2;
        min = 0x80;
        c &= 0x1f;
      } else if (c >= 0xe0 && c <= 0xef) {
        len = 3;
        min = 0x800;
        c &= 0x0f;
      } else if (c >= 0xf0 && c <= 0xf4) {
        len = 4;
        min = 0x10000;
        c &= 0x07;
      } else {
        return -1;
      }
      if (n - i < len) return -1;
      for (size_t j = 1; j < len; j++) {
        if ((d[i + j] & 0xc0) != 0x80) return -1;
        c = c << 6 | (d[i + j] & 0x3f);
      }
      if (c < min || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return -1;
      out[k++] = c;
      i += len;
    }
    break;
  case E_U16LE:
  case E_U16BE:
    if (n % 2) return -1;
    while (i < n) {
      int le = enc == E_U16LE;
      uint32_t u = le ? (uint32_t)(d[i] | d[i + 1] << 8) : (uint32_t)(d[i] << 8 | d[i + 1]);
      i += 2;
      if (u >= 0xdc00 && u <= 0xdfff) return -1;
      if (u >= 0xd800 && u <= 0xdbff) {
        if (i >= n) return -1;
        uint32_t w = le ? (uint32_t)(d[i] | d[i + 1] << 8) : (uint32_t)(d[i] << 8 | d[i + 1]);
        if (w < 0xdc00 || w > 0xdfff) return -1;
        i += 2;
        u = 0x10000 + ((u - 0xd800) << 10) + (w - 0xdc00);
      }
      out[k++] = u;
    }
    break;
  default: /* UTF-32 */
    if (n % 4) return -1;
    for (; i < n; i += 4) {
      uint32_t u = enc == E_U32LE
                       ? (uint32_t)d[i] | (uint32_t)d[i + 1] << 8 | (uint32_t)d[i + 2] << 16 | (uint32_t)d[i + 3] << 24
                       : (uint32_t)d[i] << 24 | (uint32_t)d[i + 1] << 16 | (uint32_t)d[i + 2] << 8 | (uint32_t)d[i + 3];
      if (u > 0x10ffff || (u >= 0xd800 && u <= 0xdfff)) return -1;
      out[k++] = u;
    }
    break;
  }
  *count = k;
  return 0;
}

static void put16(tb_buf *b, uint32_t u, int le) {
  unsigned char x[2] = {(unsigned char)(le ? u : u >> 8), (unsigned char)(le ? u >> 8 : u)};
  tb_buf_push(b, x, 2);
}

/* Encodes code points; 0 or -1 when one cannot be represented. */
static int encode(int enc, const uint32_t *cps, size_t count, tb_buf *b) {
  for (size_t i = 0; i < count; i++) {
    uint32_t u = cps[i];
    unsigned char x[4];
    switch (enc) {
    case E_ASCII:
    case E_LATIN1:
      if (u > (enc == E_ASCII ? 0x7fu : 0xffu)) return -1;
      x[0] = (unsigned char)u;
      tb_buf_push(b, x, 1);
      break;
    case E_UTF8:
      if (u < 0x80) {
        x[0] = (unsigned char)u;
        tb_buf_push(b, x, 1);
      } else if (u < 0x800) {
        x[0] = (unsigned char)(0xc0 | u >> 6);
        x[1] = (unsigned char)(0x80 | (u & 0x3f));
        tb_buf_push(b, x, 2);
      } else if (u < 0x10000) {
        x[0] = (unsigned char)(0xe0 | u >> 12);
        x[1] = (unsigned char)(0x80 | ((u >> 6) & 0x3f));
        x[2] = (unsigned char)(0x80 | (u & 0x3f));
        tb_buf_push(b, x, 3);
      } else {
        x[0] = (unsigned char)(0xf0 | u >> 18);
        x[1] = (unsigned char)(0x80 | ((u >> 12) & 0x3f));
        x[2] = (unsigned char)(0x80 | ((u >> 6) & 0x3f));
        x[3] = (unsigned char)(0x80 | (u & 0x3f));
        tb_buf_push(b, x, 4);
      }
      break;
    case E_U16LE:
    case E_U16BE:
      if (u >= 0x10000) {
        put16(b, 0xd800 + ((u - 0x10000) >> 10), enc == E_U16LE);
        put16(b, 0xdc00 + ((u - 0x10000) & 0x3ff), enc == E_U16LE);
      } else {
        put16(b, u, enc == E_U16LE);
      }
      break;
    default:
      for (int j = 0; j < 4; j++) x[j] = (unsigned char)(u >> (enc == E_U32LE ? 8 * j : 24 - 8 * j));
      tb_buf_push(b, x, 4);
      break;
    }
  }
  return 0;
}

int toolb_cmd_iconv(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *from = NULL, *to = NULL;
  int c;
  while ((c = tb_opts_next(&o, "f:t:")) != -1) {
    if (c == '?') return 2;
    if (c == 'f') from = o.arg;
    if (c == 't') to = o.arg;
  }
  if (!from || !to) return tb_usage_msg("missing option");
  int ef = lookup(from);
  if (ef < 0) return tb_usage("invalid argument: ", from);
  int et = lookup(to);
  if (et < 0) return tb_usage("invalid argument: ", to);
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = n ? argv[o.index] : "-";
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  uint32_t *cps;
  size_t count = 0;
  int status = 0;
  tb_buf out = {0};
  if (decode(ef, (const unsigned char *)in.data, in.len, &cps, &count) != 0) {
    tb_file_error(op, "invalid input");
    status = 2;
  } else if (encode(et, cps, count, &out) != 0) {
    tb_file_error(op, "cannot convert");
    status = 2;
  } else {
    tb_out_write(out.data, out.len);
  }
  free(cps);
  tb_buf_free(&out);
  tb_buf_free(&in);
  return status;
}
