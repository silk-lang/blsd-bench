/* dd [OPERAND]... (spec/full.md section 7) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int die(const char *name, int err) {
  tb_file_error(name, tb_reason(err));
  return 2;
}

static void err_line(uint64_t a, const char *sep, uint64_t b, const char *tail) {
  char line[96];
  size_t n = tb_format_u64(a, line);
  if (sep) {
    size_t k = strlen(sep);
    memcpy(line + n, sep, k);
    n += k;
    n += tb_format_u64(b, line + n);
  }
  size_t k = strlen(tail);
  memcpy(line + n, tail, k);
  n += k;
  line[n++] = '\n';
  (void)tb_fs_write_all(2, line, n);
}

int toolb_cmd_dd(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  const char *iname = NULL, *oname = NULL;
  int64_t bs = 512, count = -1, skip = 0, seek = 0;
  int notrunc = 0, ucase = 0, lcase = 0;
  for (int k = o.index; k < argc; k++) {
    char *a = argv[k];
    char *eq = strchr(a, '=');
    if (!eq) return tb_usage("invalid argument: ", a);
    size_t kl = (size_t)(eq - a);
    const char *val = eq + 1;
#define KEY(s) (kl == sizeof(s) - 1 && memcmp(a, s, kl) == 0)
    if (KEY("if")) {
      iname = val;
    } else if (KEY("of")) {
      oname = val;
    } else if (KEY("bs")) {
      if (tb_parse_size(val, &bs) != 0 || bs == 0) return tb_usage("invalid number: ", val);
    } else if (KEY("count") || KEY("skip") || KEY("seek")) {
      int64_t v;
      if (tb_parse_count(val, &v) != 0) return tb_usage("invalid number: ", val);
      if (KEY("count")) count = v;
      else if (KEY("skip")) skip = v;
      else seek = v;
    } else if (KEY("conv")) {
      int nt = 0, uc = 0, lc = 0;
      const char *p = val;
      for (;;) {
        const char *e = strchr(p, ',');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == 7 && memcmp(p, "notrunc", 7) == 0) nt = 1;
        else if (n == 5 && memcmp(p, "ucase", 5) == 0) uc = 1;
        else if (n == 5 && memcmp(p, "lcase", 5) == 0) lc = 1;
        else return tb_usage("invalid argument: ", val);
        if (!e) break;
        p = e + 1;
      }
      if (uc && lc) return tb_usage_msg("conflicting options");
      notrunc = nt;
      ucase = uc;
      lcase = lc;
    } else {
      return tb_usage("invalid argument: ", a);
    }
#undef KEY
  }
  const char *in_shown = iname ? iname : "-", *out_shown = oname ? oname : "-";
  int ifd = 0, ofd = 1;
  if (iname && (ifd = open(iname, O_RDONLY)) < 0) return die(in_shown, errno);
  if (oname && (ofd = open(oname, O_WRONLY | O_CREAT, 0666)) < 0) return die(out_shown, errno);
  uint64_t off = 0;
  if (seek) {
    if ((uint64_t)seek > (uint64_t)INT64_MAX / (uint64_t)bs) return die(out_shown, EIO);
    off = (uint64_t)seek * (uint64_t)bs;
    if (lseek(ofd, (off_t)off, SEEK_CUR) < 0) return die(out_shown, errno);
  }
  if (oname && !notrunc && ftruncate(ofd, (off_t)off) != 0) return die(out_shown, errno);
  size_t bsz = (size_t)bs;
  char *buf = tb_xrealloc(NULL, bsz);
  uint64_t left = skip && (uint64_t)skip > UINT64_MAX / (uint64_t)bs ? UINT64_MAX : (uint64_t)skip * (uint64_t)bs;
  while (left > 0) {
    long r = tb_read(ifd, buf, left < bsz ? (size_t)left : bsz);
    if (r < 0) return die(in_shown, errno);
    if (r == 0) break;
    left -= (uint64_t)r;
  }
  uint64_t full = 0, part = 0, total = 0;
  while (count < 0 || full + part < (uint64_t)count) {
    long r = tb_read(ifd, buf, bsz);
    if (r < 0) return die(in_shown, errno);
    if (r == 0) break;
    if ((size_t)r == bsz) full++;
    else part++;
    for (long i = 0; i < r; i++) {
      if (ucase && buf[i] >= 'a' && buf[i] <= 'z') buf[i] = (char)(buf[i] - 32);
      if (lcase && buf[i] >= 'A' && buf[i] <= 'Z') buf[i] = (char)(buf[i] + 32);
    }
    if (tb_fs_write_all(ofd, buf, (size_t)r) != 0) return die(out_shown, errno);
    total += (uint64_t)r;
  }
  free(buf);
  err_line(full, "+", part, " records in");
  err_line(full, "+", part, " records out");
  err_line(total, NULL, 0, " bytes copied");
  return 0;
}
