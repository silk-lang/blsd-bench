/* truncate -s SIZE FILE... (spec/full.md section 2) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"

int toolb_cmd_truncate(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *sarg = NULL;
  int c;
  while ((c = tb_opts_next(&o, "s:")) != -1) {
    if (c == '?') return 2;
    sarg = o.arg;
  }
  if (!sarg) return tb_usage_msg("missing option");
  char sign = sarg[0] == '+' || sarg[0] == '-' ? sarg[0] : 0;
  int64_t size;
  if (tb_parse_size(sarg + (sign ? 1 : 0), &size) != 0) return tb_usage("invalid number: ", sarg);
  if (argc - o.index < 1) return tb_usage_msg("missing operand");
  int status = 0;
  for (int k = o.index; k < argc; k++) {
    const char *f = argv[k];
    int fd = open(f, O_WRONLY | O_CREAT | O_NONBLOCK, 0666);
    if (fd < 0) {
      tb_file_error(f, tb_reason(errno));
      status = 2;
      continue;
    }
    struct stat st;
    int err = 0;
    if (fstat(fd, &st) != 0) {
      err = errno;
    } else {
      uint64_t cur = (uint64_t)st.st_size, want;
      if (sign == '+') want = cur + (uint64_t)size;
      else if (sign == '-') want = cur > (uint64_t)size ? cur - (uint64_t)size : 0;
      else want = (uint64_t)size;
      if (want > INT64_MAX) err = EIO;
      else if (ftruncate(fd, (off_t)want) != 0) err = errno;
    }
    close(fd);
    if (err) {
      tb_file_error(f, tb_reason(err));
      status = 2;
    }
  }
  return status;
}
