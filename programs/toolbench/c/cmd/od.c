/* od [-A RADIX] [-t TYPE] [FILE] (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

typedef struct {
  const char *name;
  int size;      /* bytes per unit */
  const char *fmt; /* printf format of one field, NULL for c */
} od_type;

static const od_type TYPES[] = {
    {"o1", 1, " %03o"}, {"x1", 1, " %02x"}, {"u1", 1, " %3u"}, {"d1", 1, " %4d"},
    {"c", 1, NULL},     {"o2", 2, " %06o"}, {"x2", 2, " %04x"}, {"u2", 2, " %5u"},
};

static void put_addr(const char *afmt, size_t off) {
  char tmp[32];
  int k = snprintf(tmp, sizeof tmp, afmt, (unsigned long long)off);
  tb_out_write(tmp, (size_t)k);
}

static void put_field(const od_type *t, unsigned v) {
  char tmp[16];
  int k;
  if (!t->fmt) {
    static const char esc[] = {'0', 0, 0, 0, 0, 0, 0, 'a', 'b', 't', 'n', 'v', 'f', 'r'};
    if (v < sizeof esc && esc[v]) {
      tmp[0] = tmp[1] = ' ';
      tmp[2] = '\\';
      tmp[3] = esc[v];
      k = 4;
    } else if (v >= 0x20 && v <= 0x7E) {
      tmp[0] = tmp[1] = tmp[2] = ' ';
      tmp[3] = (char)v;
      k = 4;
    } else {
      k = snprintf(tmp, sizeof tmp, " %03o", v);
    }
  } else if (strcmp(t->name, "d1") == 0) {
    k = snprintf(tmp, sizeof tmp, t->fmt, v >= 128 ? (int)v - 256 : (int)v);
  } else {
    k = snprintf(tmp, sizeof tmp, t->fmt, v);
  }
  tb_out_write(tmp, (size_t)k);
}

int toolb_cmd_od(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *radix = "o", *type = "o2";
  int c;
  while ((c = tb_opts_next(&o, "A:t:")) != -1) {
    if (c == '?') return 2;
    if (c == 'A') radix = o.arg;
    if (c == 't') type = o.arg;
  }
  const char *afmt;
  if (strcmp(radix, "o") == 0) afmt = "%07llo";
  else if (strcmp(radix, "d") == 0) afmt = "%07llu";
  else if (strcmp(radix, "x") == 0) afmt = "%06llx";
  else if (strcmp(radix, "n") == 0) afmt = NULL;
  else return tb_usage("invalid argument: ", radix);
  const od_type *t = NULL;
  for (size_t k = 0; k < sizeof TYPES / sizeof TYPES[0]; k++)
    if (strcmp(type, TYPES[k].name) == 0) t = &TYPES[k];
  if (!t) return tb_usage("invalid argument: ", type);
  int n = argc - o.index;
  if (n > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  tb_buf in = {0};
  if (tb_read_operand(n ? argv[o.index] : "-", &in) != 0) return 2;
  const unsigned char *d = (const unsigned char *)in.data;
  int starred = 0;
  for (size_t off = 0; off < in.len; off += 16) {
    size_t k = in.len - off < 16 ? in.len - off : 16;
    if (k == 16 && off >= 16 && memcmp(d + off, d + off - 16, 16) == 0) {
      if (!starred) tb_out_str("*\n");
      starred = 1;
      continue;
    }
    starred = 0;
    if (afmt) put_addr(afmt, off);
    if (t->size == 1) {
      for (size_t i = 0; i < k; i++) put_field(t, d[off + i]);
    } else {
      for (size_t i = 0; i < k; i += 2)
        put_field(t, d[off + i] | (i + 1 < k ? (unsigned)d[off + i + 1] << 8 : 0u));
    }
    tb_out_byte('\n');
  }
  if (afmt) {
    put_addr(afmt, in.len);
    tb_out_byte('\n');
  }
  tb_buf_free(&in);
  return 0;
}
