/* touch [-c] [-d @EPOCH] FILE... (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"

int toolb_cmd_touch(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int nocreate = 0, c;
  const char *darg = NULL;
  while ((c = tb_opts_next(&o, "cd:")) != -1) {
    if (c == '?') return 2;
    if (c == 'c') nocreate = 1;
    if (c == 'd') darg = o.arg;
  }
  struct timespec ts[2], *times = NULL;
  if (darg) {
    int64_t v;
    if (darg[0] != '@' || tb_parse_int(darg + 1, &v) != 0) return tb_usage("invalid number: ", darg);
    ts[0].tv_sec = (time_t)v;
    ts[0].tv_nsec = 0;
    ts[1] = ts[0];
    times = ts;
  }
  if (argc - o.index < 1) return tb_usage_msg("missing operand");
  int status = 0;
  for (int k = o.index; k < argc; k++) {
    const char *f = argv[k];
    if (utimensat(AT_FDCWD, f, times, 0) == 0) continue;
    if (errno == ENOENT) {
      if (nocreate) continue;
      int fd = open(f, O_WRONLY | O_CREAT | O_NONBLOCK, 0666);
      if (fd >= 0) {
        close(fd);
        if (utimensat(AT_FDCWD, f, times, 0) == 0) continue;
      }
    }
    tb_file_error(f, tb_reason(errno));
    status = 2;
  }
  return status;
}
