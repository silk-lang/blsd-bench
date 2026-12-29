/* paste [-s] [-d LIST] [FILE]... (spec/small.md) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* A delimiter is one byte or empty (len 0, from "\0"). */
typedef struct {
  char c;
  size_t len;
} delim;

static delim *delims;
static size_t ndelims;

/* Delimiter before the j-th part of an output line (j >= 1). */
static void put_delim(size_t j) {
  const delim *d = &delims[(j - 1) % ndelims];
  tb_out_write(&d->c, d->len);
}

static int parse_delims(const char *s) {
  size_t n = strlen(s);
  delims = tb_xrealloc(NULL, (n ? n : 1) * sizeof *delims);
  ndelims = 0;
  for (size_t i = 0; i < n; i++) {
    delim d = {s[i], 1};
    if (s[i] == '\\') {
      if (i + 1 >= n) return -1;
      char e = s[++i];
      if (e == '\\') d.c = '\\';
      else if (e == 'n') d.c = '\n';
      else if (e == 't') d.c = '\t';
      else if (e == '0') d.len = 0;
      else return -1;
    }
    delims[ndelims++] = d;
  }
  return 0;
}

int toolb_cmd_paste(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int serial = 0, c;
  const char *darg = NULL;
  while ((c = tb_opts_next(&o, "sd:")) != -1) {
    if (c == '?') return 2;
    if (c == 's') serial = 1;
    if (c == 'd') darg = o.arg;
  }
  if (darg) {
    if (darg[0] == 0) return tb_usage("invalid argument: ", "");
    if (parse_delims(darg) != 0) {
      free(delims);
      return tb_usage("invalid argument: ", darg);
    }
  } else {
    parse_delims("\t");
  }
  static char *dash[] = {"-"};
  char **ops = argv + o.index;
  int nops = argc - o.index;
  if (nops == 0) {
    ops = dash;
    nops = 1;
  }
  int dashes = 0;
  for (int i = 0; i < nops; i++)
    if (strcmp(ops[i], "-") == 0) dashes++;
  if (dashes > 1) {
    free(delims);
    return tb_usage("invalid argument: ", "-");
  }
  int *fds = tb_xrealloc(NULL, (size_t)nops * sizeof *fds);
  int status = 0;
  for (int i = 0; i < nops; i++) {
    fds[i] = tb_open_input(ops[i]);
    if (fds[i] < 0) {
      tb_file_error(ops[i], tb_reason(errno));
      status = 2;
    }
  }
  tb_buf *bufs = tb_xrealloc(NULL, (size_t)nops * sizeof *bufs);
  memset(bufs, 0, (size_t)nops * sizeof *bufs);
  for (int i = 0; i < nops && status == 0; i++) {
    if (tb_read_all(fds[i], &bufs[i]) != 0) {
      tb_file_error(ops[i], tb_reason(errno));
      status = 2;
    }
  }
  for (int i = 0; i < nops; i++)
    if (fds[i] >= 0) tb_close_input(fds[i]);
  if (status == 0) {
    const char *p;
    size_t n;
    if (serial) {
      for (int i = 0; i < nops; i++) {
        size_t pos = 0, j = 0;
        while (tb_split_next(bufs[i].data, bufs[i].len, &pos, &p, &n)) {
          if (j) put_delim(j);
          tb_out_write(p, tb_line_content(p, n));
          j++;
        }
        tb_out_byte('\n');
      }
    } else {
      size_t *pos = tb_xrealloc(NULL, (size_t)nops * sizeof *pos);
      memset(pos, 0, (size_t)nops * sizeof *pos);
      for (;;) {
        int more = 0;
        for (int i = 0; i < nops; i++)
          if (pos[i] < bufs[i].len) more = 1;
        if (!more) break;
        for (int i = 0; i < nops; i++) {
          if (i) put_delim((size_t)i);
          if (tb_split_next(bufs[i].data, bufs[i].len, &pos[i], &p, &n))
            tb_out_write(p, tb_line_content(p, n));
        }
        tb_out_byte('\n');
      }
      free(pos);
    }
  }
  for (int i = 0; i < nops; i++) tb_buf_free(&bufs[i]);
  free(bufs);
  free(fds);
  free(delims);
  return status;
}
