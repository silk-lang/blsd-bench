/* split [-l LINES | -b BYTES] [-a LEN] [FILE [PREFIX]] (spec/standard.md) */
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

/* Creates name (0666 before umask), writes data; reports and returns -1. */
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

int toolb_cmd_split(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *larg = NULL, *barg = NULL, *aarg = NULL;
  int c;
  while ((c = tb_opts_next(&o, "l:b:a:")) != -1) {
    if (c == '?') return 2;
    if (c == 'l') larg = o.arg;
    if (c == 'b') barg = o.arg;
    if (c == 'a') aarg = o.arg;
  }
  if (larg && barg) return tb_usage_msg("conflicting options");
  int64_t width = 2, size = 1000;
  if (aarg && (tb_parse_count(aarg, &width) != 0 || width == 0)) return tb_usage("invalid number: ", aarg);
  const char *sarg = barg ? barg : larg;
  if (sarg && (tb_parse_count(sarg, &size) != 0 || size == 0)) return tb_usage("invalid number: ", sarg);
  int n = argc - o.index;
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  const char *op = n ? argv[o.index] : "-";
  const char *prefix = n > 1 ? argv[o.index + 1] : "x";
  tb_buf in = {0};
  if (tb_read_operand(op, &in) != 0) return 2;
  /* Number of suffixes: 26^width, saturated (26^14 exceeds 64 bits). */
  uint64_t limit = UINT64_MAX;
  if (width < 14) {
    limit = 1;
    for (int64_t k = 0; k < width; k++) limit *= 26;
  }
  size_t plen = strlen(prefix), w = (size_t)width;
  char *name = tb_xrealloc(NULL, plen + w + 1);
  memcpy(name, prefix, plen);
  name[plen + w] = 0;
  int status = 0;
  size_t pos = 0;
  for (uint64_t k = 0; pos < in.len; k++) {
    size_t end;
    if (barg) {
      end = in.len - pos < (uint64_t)size ? in.len : pos + (size_t)size;
    } else {
      end = pos;
      const char *p;
      size_t len;
      for (int64_t l = 0; l < size && tb_split_next(in.data, in.len, &end, &p, &len); l++) {
      }
    }
    if (k >= limit) {
      tb_diag("output file suffixes exhausted");
      status = 2;
      break;
    }
    uint64_t v = k;
    for (size_t d = w; d > 0; d--) {
      name[plen + d - 1] = (char)('a' + v % 26);
      v /= 26;
    }
    if (write_file(name, in.data + pos, end - pos) != 0) {
      status = 2;
      break;
    }
    pos = end;
  }
  free(name);
  tb_buf_free(&in);
  return status;
}
