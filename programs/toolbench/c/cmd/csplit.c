/* csplit [-f PREFIX] [-n DIGITS] FILE PATTERN... (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

typedef struct {
  const char *p;
  size_t n;
} line;

static const char *prefix = "xx";
static size_t digits = 2;
static char **created;
static size_t ncreated;

static int write_file(const char *name, const char *data, size_t n) {
  int fd;
  do {
    fd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0) {
    tb_file_error(name, tb_reason(errno));
    return -1;
  }
  while (n > 0) {
    ssize_t w = write(fd, data, n);
    if (w < 0) {
      if (errno == EINTR) continue;
      int e = errno;
      close(fd);
      tb_file_error(name, tb_reason(e));
      return -1;
    }
    data += w;
    n -= (size_t)w;
  }
  close(fd);
  return 0;
}

/* Writes lines [a, b) as the next piece and prints its size. */
static int emit(const line *ls, size_t a, size_t b) {
  char num[24];
  size_t nl = tb_format_u64(ncreated, num), plen = strlen(prefix);
  size_t zeros = digits > nl ? digits - nl : 0;
  char *name = tb_xrealloc(NULL, plen + zeros + nl + 1);
  memcpy(name, prefix, plen);
  memset(name + plen, '0', zeros);
  memcpy(name + plen + zeros, num, nl + 1);
  const char *start = a < b ? ls[a].p : "";
  size_t size = a < b ? (size_t)(ls[b - 1].p + ls[b - 1].n - start) : 0;
  if (write_file(name, start, size) != 0) {
    free(name);
    return -1;
  }
  created = tb_xrealloc(created, (ncreated + 1) * sizeof *created);
  created[ncreated++] = name;
  tb_out_u64(size);
  tb_out_byte('\n');
  return 0;
}

/* Removes this run's files and reports "TEXT: MSG". */
static int fail(const char *text, const char *msg) {
  for (size_t k = 0; k < ncreated; k++) unlink(created[k]);
  size_t a = strlen(text), b = strlen(msg);
  char *line_ = tb_xrealloc(NULL, a + b + 1);
  memcpy(line_, text, a);
  memcpy(line_ + a, msg, b + 1);
  tb_diag(line_);
  free(line_);
  return 2;
}

static int contains(const char *h, size_t hn, const char *needle, size_t nn) {
  if (nn == 0) return 1;
  if (nn > hn) return 0;
  for (size_t i = 0; i + nn <= hn; i++)
    if (h[i] == needle[0] && memcmp(h + i, needle, nn) == 0) return 1;
  return 0;
}

int toolb_cmd_csplit(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *narg = NULL;
  int c;
  while ((c = tb_opts_next(&o, "f:n:")) != -1) {
    if (c == '?') return 2;
    if (c == 'f') prefix = o.arg;
    if (c == 'n') narg = o.arg;
  }
  if (narg) {
    int64_t d;
    if (tb_parse_count(narg, &d) != 0 || d == 0) return tb_usage("invalid number: ", narg);
    digits = (size_t)d;
  }
  int n = argc - o.index;
  if (n < 2) return tb_usage_msg("missing operand");
  char **pats = argv + o.index + 1;
  int npats = n - 1;
  for (int k = 0; k < npats; k++) {
    const char *p = pats[k];
    size_t len = strlen(p);
    int64_t v;
    if (tb_parse_count(p, &v) == 0 && v >= 1) continue;
    if (len >= 2 && p[0] == '/' && p[len - 1] == '/') continue;
    return tb_usage("invalid argument: ", p);
  }
  const char *op = argv[o.index];
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  line *ls = NULL;
  size_t nls = 0, cap = 0, pos = 0;
  const char *p;
  size_t len;
  while (tb_split_next(in.data, in.len, &pos, &p, &len)) {
    if (nls == cap) {
      cap = cap ? cap * 2 : 64;
      ls = tb_xrealloc(ls, cap * sizeof *ls);
    }
    ls[nls].p = p;
    ls[nls++].n = len;
  }
  int status = 0;
  size_t cur = 0;
  for (int k = 0; k < npats && !status; k++) {
    const char *pat = pats[k];
    int64_t v;
    if (tb_parse_count(pat, &v) == 0) {
      uint64_t t = (uint64_t)v - 1;
      if (t < cur || t > nls || (t == cur && k > 0)) {
        status = fail(pat, ": line number out of range");
        break;
      }
      if (emit(ls, cur, (size_t)t) != 0) status = 2;
      cur = (size_t)t;
    } else {
      size_t plen = strlen(pat), tlen = plen - 2;
      size_t i = k == 0 ? cur : cur + 1;
      while (i < nls && !contains(ls[i].p, tb_line_content(ls[i].p, ls[i].n), pat + 1, tlen)) i++;
      if (i >= nls) {
        status = fail(pat, ": match not found");
        break;
      }
      if (emit(ls, cur, i) != 0) status = 2;
      cur = i;
    }
  }
  if (!status && emit(ls, cur, nls) != 0) status = 2;
  for (size_t k = 0; k < ncreated; k++) free(created[k]);
  free(created);
  free(ls);
  tb_buf_free(&in);
  return status;
}
