/* stat [-L] [-c FORMAT] PATH... (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

int toolb_cmd_stat(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  const char *fmt = "%n %F %a %s";
  int follow = 0, c;
  while ((c = tb_opts_next(&o, "Lc:")) != -1) {
    if (c == '?') return 2;
    if (c == 'L') follow = 1;
    if (c == 'c') fmt = o.arg;
  }
  if (argc - o.index < 1) return tb_usage_msg("missing operand");
  int status = 0;
  for (int i = o.index; i < argc; i++) {
    const char *op = argv[i];
    struct stat st;
    if (tb_fs_stat_report(op, &st, follow) != 0) {
      status = 2;
      continue;
    }
    for (const char *f = fmt; *f; f++) {
      if (*f != '%' || f[1] == 0) {
        tb_out_byte((unsigned char)*f);
        continue;
      }
      char d = *++f;
      char buf[72];
      switch (d) {
      case 'n': tb_out_str(op); break;
      case 'F': tb_out_str(tb_fs_type_name(st.st_mode)); break;
      case 's': tb_out_i64((int64_t)st.st_size); break;
      case 'a':
        tb_out_write(buf, tb_format_base((uint64_t)(st.st_mode & 07777), 8, 0, buf));
        break;
      case 'A':
        tb_fs_mode_string(st.st_mode, buf);
        tb_out_str(buf);
        break;
      case 'Y': {
        /* Seconds truncated toward zero, as the float st_mtime would be. */
        int64_t sec = (int64_t)st.st_mtim.tv_sec;
        if (sec < 0 && st.st_mtim.tv_nsec > 0) sec++;
        tb_out_i64(sec);
        break;
      }
      case 'h': tb_out_u64((uint64_t)st.st_nlink); break;
      case '%': tb_out_byte('%'); break;
      default:
        tb_out_byte('%');
        tb_out_byte((unsigned char)d);
      }
    }
    tb_out_byte('\n');
  }
  return status;
}
