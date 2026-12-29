/* seq [-w] [-s SEP] [FIRST [INCR]] LAST (spec/standard.md) */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"
#include "toolb/stream.h"

int toolb_cmd_seq(int argc, char **argv) {
  const char *sep = "\n";
  int wide = 0, i = 1;
  /* Own option scan: "-" followed by a digit is an operand. */
  while (i < argc) {
    const char *a = argv[i];
    if (strcmp(a, "--") == 0) {
      i++;
      break;
    }
    if (a[0] != '-' || a[1] == 0 || (a[1] >= '0' && a[1] <= '9')) break;
    for (size_t j = 1; a[j]; j++) {
      if (a[j] == 'w') {
        wide = 1;
      } else if (a[j] == 's') {
        if (a[j + 1]) {
          sep = a + j + 1;
        } else {
          if (++i >= argc) return tb_usage("missing argument: ", "-s");
          sep = argv[i];
        }
        break;
      } else {
        char letter[3] = {'-', a[j], 0};
        return tb_usage("invalid option: ", letter);
      }
    }
    i++;
  }
  int n = argc - i;
  if (n < 1) return tb_usage_msg("missing operand");
  if (n > 3) return tb_usage("extra operand: ", argv[i + 3]);
  int64_t vals[3];
  for (int k = 0; k < n; k++)
    if (tb_parse_int(argv[i + k], &vals[k]) != 0) return tb_usage("invalid number: ", argv[i + k]);
  int64_t first = 1, incr = 1, last = vals[n - 1];
  if (n >= 2) first = vals[0];
  if (n == 3) {
    incr = vals[1];
    if (incr == 0) return tb_usage("invalid argument: ", argv[i + 1]);
  }
  char a[24], b[24];
  size_t width = tb_format_i64(first, a), wl = tb_format_i64(last, b);
  if (wl > width) width = wl;
  size_t seplen = strlen(sep);
  int any = 0;
  for (int64_t v = first; incr > 0 ? v <= last : v >= last; v += incr) {
    if (any) tb_out_write(sep, seplen);
    any = 1;
    char d[24];
    size_t len = tb_format_i64(v, d);
    if (wide && len < width) {
      size_t neg = v < 0;
      tb_out_write(d, neg);
      tb_out_repeat('0', width - len);
      tb_out_write(d + neg, len - neg);
    } else {
      tb_out_write(d, len);
    }
  }
  if (any) tb_out_byte('\n');
  return 0;
}
