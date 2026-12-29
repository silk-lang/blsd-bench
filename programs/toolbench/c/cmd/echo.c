/* echo [-n]... [ARG]... (spec/standard.md): no option parsing. */
#define _POSIX_C_SOURCE 200809L
#include <string.h>

#include "toolb/stream.h"

int toolb_cmd_echo(int argc, char **argv) {
  int i = 1;
  while (i < argc && strcmp(argv[i], "-n") == 0) i++;
  int newline = i == 1;
  for (int k = i; k < argc; k++) {
    if (k > i) tb_out_byte(' ');
    tb_out_str(argv[k]);
  }
  if (newline) tb_out_byte('\n');
  return 0;
}
