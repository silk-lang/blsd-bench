/* yes [STRING]... (spec/standard.md): forever, until SIGPIPE. */
#define _POSIX_C_SOURCE 200809L
#include <string.h>

#include "toolb/stream.h"

int toolb_cmd_yes(int argc, char **argv) {
  tb_buf line = {0};
  if (argc < 2) {
    tb_buf_push(&line, "y", 1);
  }
  for (int k = 1; k < argc; k++) {
    if (k > 1) tb_buf_push(&line, " ", 1);
    tb_buf_push(&line, argv[k], strlen(argv[k]));
  }
  tb_buf_push(&line, "\n", 1);
  /* Repeat the line into a chunk of about 8 KiB. */
  tb_buf chunk = {0};
  do {
    tb_buf_push(&chunk, line.data, line.len);
  } while (chunk.len + line.len <= 8192);
  for (;;) tb_out_write(chunk.data, chunk.len);
}
