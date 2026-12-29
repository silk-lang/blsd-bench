/* uuencode [FILE] NAME (spec/full.md section 5) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int uu_char(unsigned v) { return v == 0 ? 0x60 : 0x20 + (int)v; }

int toolb_cmd_uuencode(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int n = argc - o.index;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 2) return tb_usage("extra operand: ", argv[o.index + 2]);
  const char *name = argv[argc - 1];
  unsigned mode = 0644;
  char *data;
  size_t len;
  if (n == 2 && strcmp(argv[o.index], "-") != 0) {
    const char *src = argv[o.index];
    int fd = open(src, O_RDONLY);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) != 0 || tb_fs_read_file(src, &data, &len) != 0) {
      int e = errno;
      if (fd >= 0) close(fd);
      tb_file_error(src, tb_reason(e));
      return 2;
    }
    close(fd);
    mode = st.st_mode & 0777;
  } else if (tb_fs_read_file("-", &data, &len) != 0) {
    tb_file_error("-", tb_reason(errno));
    return 2;
  }
  char m[8];
  int mk = 0;
  for (int s = 6; s >= 0; s -= 3)
    if ((mode >> s) || s == 0) m[mk++] = (char)('0' + ((mode >> s) & 7));
  m[mk] = 0;
  tb_out_str("begin ");
  tb_out_str(m);
  tb_out_byte(' ');
  tb_out_str(name);
  tb_out_byte('\n');
  const unsigned char *b = (const unsigned char *)data;
  for (size_t i = 0; i < len; i += 45) {
    size_t cn = len - i < 45 ? len - i : 45;
    tb_out_byte(0x20 + (int)cn);
    for (size_t k = 0; k < cn; k += 3) {
      unsigned a = b[i + k], bb = k + 1 < cn ? b[i + k + 1] : 0, cc = k + 2 < cn ? b[i + k + 2] : 0;
      tb_out_byte(uu_char(a >> 2));
      tb_out_byte(uu_char(((a & 3) << 4) | (bb >> 4)));
      tb_out_byte(uu_char(((bb & 15) << 2) | (cc >> 6)));
      tb_out_byte(uu_char(cc & 63));
    }
    tb_out_byte('\n');
  }
  tb_out_str("`\nend\n");
  free(data);
  return 0;
}
