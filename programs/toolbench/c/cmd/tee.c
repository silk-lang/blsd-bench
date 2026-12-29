/* tee [-a] [FILE]... (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* Writes all of p to fd; 0 or -1 with errno. */
static int write_full(int fd, const unsigned char *p, size_t n) {
  while (n > 0) {
    ssize_t w = write(fd, p, n);
    if (w < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    p += w;
    n -= (size_t)w;
  }
  return 0;
}

int toolb_cmd_tee(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int append = 0, c;
  while ((c = tb_opts_next(&o, "a")) != -1) {
    if (c == '?') return 2;
    append = 1;
  }
  char **ops = argv + o.index;
  int n = argc - o.index;
  int flags = O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC);
  int *fds = tb_xrealloc(NULL, (size_t)(n ? n : 1) * sizeof *fds);
  int status = 0;
  for (int i = 0; i < n; i++) {
    do {
      fds[i] = open(ops[i], flags, 0666);
    } while (fds[i] < 0 && errno == EINTR);
    if (fds[i] < 0) {
      tb_file_error(ops[i], tb_reason(errno));
      status = 2;
    }
  }
  static unsigned char buf[65536];
  for (;;) {
    long r = tb_read(0, buf, sizeof buf);
    if (r < 0) {
      tb_file_error("-", tb_reason(errno));
      status = 2;
      break;
    }
    if (r == 0) break;
    tb_out_write(buf, (size_t)r);
    for (int i = 0; i < n; i++) {
      if (fds[i] < 0) continue;
      if (write_full(fds[i], buf, (size_t)r) != 0) {
        tb_file_error(ops[i], tb_reason(errno));
        close(fds[i]);
        fds[i] = -1;
        status = 2;
      }
    }
  }
  for (int i = 0; i < n; i++)
    if (fds[i] >= 0) close(fds[i]);
  free(fds);
  return status;
}
