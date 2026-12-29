/* uudecode [-o OUTFILE] [FILE] (spec/full.md section 5) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/archive.h"
#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int data_error(const char *op) {
  tb_file_error(op, "invalid input");
  return 2;
}

int toolb_cmd_uudecode(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *target = NULL;
  int c;
  while ((c = tb_opts_next(&o, "o:")) != -1) {
    if (c == '?') return 2;
    target = o.arg;
  }
  int nops = argc - o.index;
  if (nops > 1) return tb_usage("extra operand: ", argv[o.index + 1]);
  const char *op = nops ? argv[o.index] : "-";
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  size_t pos = 0, n;
  const char *p;
  unsigned mode = 0;
  const char *name = NULL;
  size_t namelen = 0;
  while (tb_split_next(in.data, in.len, &pos, &p, &n)) {
    n = tb_line_content(p, n);
    if (n < 6 || memcmp(p, "begin ", 6) != 0) continue;
    size_t k = 6;
    unsigned m = 0;
    while (k < n && p[k] >= '0' && p[k] <= '7') m = (m * 8 + (unsigned)(p[k++] - '0')) & 0777;
    if (k == 6 || k >= n || p[k] != ' ' || k + 1 >= n) continue;
    mode = m;
    name = p + k + 1;
    namelen = n - k - 1;
    break;
  }
  if (!name) {
    tb_buf_free(&in);
    return data_error(op);
  }
  tb_buf out = {0};
  int ended = 0, bad = 0;
  while (tb_split_next(in.data, in.len, &pos, &p, &n)) {
    n = tb_line_content(p, n);
    if (n == 3 && memcmp(p, "end", 3) == 0) {
      ended = 1;
      break;
    }
    if (n == 0) continue;
    const unsigned char *l = (const unsigned char *)p;
    size_t cnt = (size_t)((l[0] - 32) & 63), need = (cnt + 2) / 3 * 4;
    if (n - 1 < need) {
      bad = 1;
      break;
    }
    unsigned char chunk[64];
    size_t cn = 0;
    for (size_t k = 1; k < 1 + need; k += 4) {
      unsigned a = (l[k] - 32) & 63, b = (l[k + 1] - 32) & 63, cc = (l[k + 2] - 32) & 63,
               d = (l[k + 3] - 32) & 63;
      chunk[cn++] = (unsigned char)((a << 2 | b >> 4) & 255);
      chunk[cn++] = (unsigned char)((b << 4 | cc >> 2) & 255);
      chunk[cn++] = (unsigned char)((cc << 6 | d) & 255);
    }
    tb_buf_push(&out, chunk, cnt);
  }
  char *nm = tb_xrealloc(NULL, namelen + 1);
  memcpy(nm, name, namelen);
  nm[namelen] = 0;
  int status = 0;
  if (bad || !ended || (!target && tb_ar_unsafe_name(nm))) {
    status = data_error(op);
  } else if (target && strcmp(target, "-") == 0) {
    tb_out_write(out.data, out.len);
  } else {
    const char *path = target ? target : nm;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    int e = 0;
    if (fd < 0) {
      e = errno;
    } else {
      if (fchmod(fd, mode) != 0 || tb_fs_write_all(fd, out.data, out.len) != 0) e = errno;
      close(fd);
    }
    if (e) {
      tb_file_error(path, tb_reason(e));
      status = 2;
    }
  }
  free(nm);
  tb_buf_free(&out);
  tb_buf_free(&in);
  return status;
}
