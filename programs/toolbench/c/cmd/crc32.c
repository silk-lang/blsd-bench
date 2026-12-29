/* crc32 [FILE]... (spec/full.md section 4) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdint.h>

#include "toolb/diag.h"
#include "toolb/digest.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_crc32(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  char *dash[] = {"-"};
  char **ops = o.index < argc ? argv + o.index : dash;
  int nops = o.index < argc ? argc - o.index : 1;
  int status = 0;
  static unsigned char buf[65536];
  for (int k = 0; k < nops; k++) {
    const char *op = ops[k];
    int fd = tb_open_input(op);
    uint32_t crc = 0;
    long r = fd < 0 ? -1 : 0;
    while (fd >= 0 && (r = tb_read(fd, buf, sizeof buf)) > 0) crc = tb_crc32_update(crc, buf, (size_t)r);
    int e = errno;
    if (fd >= 0) tb_close_input(fd);
    if (r < 0) {
      tb_file_error(op, tb_reason(e));
      status = 2;
      continue;
    }
    static const char digits[] = "0123456789abcdef";
    for (int s = 28; s >= 0; s -= 4) tb_out_byte(digits[(crc >> s) & 15]);
    tb_out_str("  ");
    tb_out_str(op);
    tb_out_byte('\n');
  }
  return status;
}
