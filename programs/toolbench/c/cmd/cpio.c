/* cpio -o|-i|-t [-d] [-v] (spec/full.md section 8): SVR4 newc archives. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "toolb/archive.h"
#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static void err_raw(const char *s) {
  size_t n = strlen(s);
  char *line = tb_xrealloc(NULL, n + 1);
  memcpy(line, s, n);
  line[n] = '\n';
  (void)tb_fs_write_all(2, line, n + 1);
  free(line);
}

static const char HEXU[] = "0123456789ABCDEF";

static void put_hex8(tb_buf *b, uint64_t v) {
  char h[8];
  for (int k = 7; k >= 0; k--) {
    h[k] = HEXU[v & 15];
    v >>= 4;
  }
  tb_buf_push(b, h, 8);
}

static const unsigned char ZEROS[512];

static void entry(tb_buf *b, const uint64_t f[11], const char *name, size_t nl, const char *body, size_t bn) {
  tb_buf_push(b, "070701", 6);
  for (int k = 0; k < 11; k++) put_hex8(b, f[k]);
  put_hex8(b, nl + 1);
  put_hex8(b, 0);
  tb_buf_push(b, name, nl);
  tb_buf_push(b, "", 1);
  tb_buf_push(b, ZEROS, (4 - (110 + nl + 1) % 4) % 4);
  tb_buf_push(b, body, bn);
  tb_buf_push(b, ZEROS, (4 - bn % 4) % 4);
}

static int hexval(int c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static int create(int verbose) {
  tb_buf in = {0};
  if (tb_read_operand("-", &in) != 0) return 2;
  tb_buf out = {0};
  size_t pos = 0, len;
  const char *p;
  uint64_t ino = 0;
  int status = 0;
  while (tb_split_next(in.data, in.len, &pos, &p, &len)) {
    size_t nl = tb_line_content(p, len);
    char *name = tb_xrealloc(NULL, nl + 1);
    memcpy(name, p, nl);
    name[nl] = 0;
    struct stat st;
    char *body = NULL;
    size_t bn = 0;
    int e = 0;
    if (lstat(name, &st) != 0) {
      e = errno;
    } else if (S_ISREG(st.st_mode)) {
      if (tb_fs_read_file(name, &body, &bn) != 0) e = errno;
    } else if (S_ISLNK(st.st_mode)) {
      body = tb_fs_readlink(name);
      if (!body) e = errno;
      else bn = strlen(body);
    }
    if (e) {
      tb_file_error(name, tb_reason(e));
      status = 2;
      free(name);
      continue;
    }
    ino++;
    uint64_t f[11] = {ino, (uint64_t)st.st_mode, 0, 0, S_ISDIR(st.st_mode) ? 2u : 1u, (uint64_t)st.st_mtime, bn,
                      0, 0, 0, 0};
    entry(&out, f, name, nl, body, bn);
    if (verbose) err_raw(name);
    free(body);
    free(name);
  }
  uint64_t tf[11] = {0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0};
  entry(&out, tf, "TRAILER!!!", 10, NULL, 0);
  tb_buf_push(&out, ZEROS, (512 - out.len % 512) % 512);
  tb_out_write(out.data, out.len);
  tb_buf_free(&out);
  tb_buf_free(&in);
  return status;
}

static int extract(int list, int parents, int verbose) {
  tb_buf in = {0};
  if (tb_read_operand("-", &in) != 0) return 2;
  const unsigned char *d = (const unsigned char *)in.data;
  size_t n = in.len, pos = 0;
  tb_ar_dirs dirs = {0};
  int status = 0, bad = 0;
  for (;;) {
    if (n - pos < 110 || memcmp(d + pos, "070701", 6) != 0) {
      bad = 1;
      break;
    }
    uint64_t f[13];
    for (int k = 0; k < 13 && !bad; k++) {
      uint64_t v = 0;
      for (int j = 0; j < 8; j++) {
        int h = hexval(d[pos + 6 + 8 * (size_t)k + (size_t)j]);
        if (h < 0) {
          bad = 1;
          break;
        }
        v = v * 16 + (uint64_t)h;
      }
      f[k] = v;
    }
    if (bad) break;
    uint64_t fmode = f[1], mtime = f[5], filesize = f[6], namesize = f[11];
    if (namesize == 0 || namesize > n - pos - 110) {
      bad = 1;
      break;
    }
    char *name = tb_xrealloc(NULL, (size_t)namesize);
    memcpy(name, d + pos + 110, (size_t)namesize - 1);
    name[namesize - 1] = 0;
    int trailer = namesize - 1 == 10 && memcmp(d + pos + 110, "TRAILER!!!", 10) == 0;
    pos += 110 + (size_t)namesize;
    pos += (4 - pos % 4) % 4;
    if (trailer) {
      free(name);
      break;
    }
    if (pos > n || filesize > n - pos) {
      free(name);
      bad = 1;
      break;
    }
    const char *body = in.data + pos;
    pos += (size_t)filesize;
    pos += (4 - pos % 4) % 4;
    if (list) {
      tb_out_str(name);
      tb_out_byte('\n');
      if (verbose) err_raw(name);
      free(name);
      continue;
    }
    mode_t fm = (mode_t)fmode;
    int kind = S_ISREG(fm) ? 'f' : S_ISDIR(fm) ? 'd' : S_ISLNK(fm) ? 'l' : 0;
    if (kind) {
      if (tb_ar_unsafe_name(name)) {
        tb_file_error(name, "unsafe path");
        status = 2;
      } else {
        char *link = tb_xrealloc(NULL, (size_t)filesize + 1);
        memcpy(link, body, (size_t)filesize);
        link[filesize] = 0;
        int e = tb_ar_extract(name, kind, fmode, (int64_t)mtime, body, (size_t)filesize, link, parents, &dirs);
        free(link);
        if (e) {
          tb_file_error(name, tb_reason(e));
          status = 2;
        } else if (verbose) {
          err_raw(name);
        }
      }
    }
    free(name);
  }
  tb_ar_finish_dirs(&dirs);
  if (bad) {
    tb_file_error("-", "invalid input");
    status = 2;
  }
  tb_buf_free(&in);
  return status;
}

int toolb_cmd_cpio(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int mo = 0, mi = 0, mt = 0, parents = 0, verbose = 0, c;
  while ((c = tb_opts_next(&o, "oitdv")) != -1) {
    if (c == '?') return 2;
    if (c == 'o') mo = 1;
    if (c == 'i') mi = 1;
    if (c == 't') mt = 1;
    if (c == 'd') parents = 1;
    if (c == 'v') verbose = 1;
  }
  if (mo + mi + mt > 1) return tb_usage_msg("conflicting options");
  if (mo + mi + mt == 0) return tb_usage_msg("missing option");
  if (argc > o.index) return tb_usage("extra operand: ", argv[o.index]);
  if (mo) return create(verbose);
  return extract(mt, parents, verbose);
}
