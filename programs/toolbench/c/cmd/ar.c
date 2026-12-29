/* ar KEY ARCHIVE [FILE]... (spec/full.md section 8) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/numconv.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

typedef struct {
  char *name;
  char *body; /* malloc'd copy */
  size_t n;
} member;

static member *mem;
static size_t nmem;

static char *dup_n(const char *s, size_t n) {
  char *p = tb_xrealloc(NULL, n + 1);
  if (n) memcpy(p, s, n);
  p[n] = 0;
  return p;
}

static void add_member(char *name, char *body, size_t n) {
  mem = tb_xrealloc(mem, (nmem + 1) * sizeof *mem);
  mem[nmem].name = name;
  mem[nmem].body = body;
  mem[nmem].n = n;
  nmem++;
}

static int parse(const char *d, size_t n) {
  if (n < 8 || memcmp(d, "!<arch>\n", 8) != 0) return -1;
  size_t pos = 8;
  while (pos < n) {
    if (n - pos < 60 || d[pos + 58] != '`' || d[pos + 59] != '\n') return -1;
    const char *h = d + pos;
    size_t nl = 16;
    while (nl > 0 && h[nl - 1] == ' ') nl--;
    if (nl > 0 && h[nl - 1] == '/') nl--;
    size_t sl = 10;
    while (sl > 0 && h[48 + sl - 1] == ' ') sl--;
    if (sl == 0) return -1;
    size_t size = 0;
    for (size_t k = 0; k < sl; k++) {
      char c = h[48 + k];
      if (c < '0' || c > '9') return -1;
      size = size * 10 + (size_t)(c - '0');
    }
    pos += 60;
    if (size > n - pos) return -1;
    add_member(dup_n(h, nl), dup_n(d + pos, size), size);
    pos += size + (size & 1);
  }
  return 0;
}

static void pad_field(tb_buf *b, const char *s, size_t n, size_t width) {
  tb_buf_push(b, s, n);
  for (size_t k = n; k < width; k++) tb_buf_push(b, " ", 1);
}

static int write_archive(const char *archive) {
  tb_buf b = {0};
  tb_buf_push(&b, "!<arch>\n", 8);
  for (size_t i = 0; i < nmem; i++) {
    size_t nl = strlen(mem[i].name);
    char *nm = tb_xrealloc(NULL, nl + 2);
    memcpy(nm, mem[i].name, nl);
    nm[nl] = '/';
    pad_field(&b, nm, nl + 1, 16);
    free(nm);
    pad_field(&b, "0", 1, 12);
    pad_field(&b, "0", 1, 6);
    pad_field(&b, "0", 1, 6);
    pad_field(&b, "644", 3, 8);
    char sz[21];
    size_t sn = tb_format_u64(mem[i].n, sz);
    pad_field(&b, sz, sn, 10);
    tb_buf_push(&b, "`\n", 2);
    tb_buf_push(&b, mem[i].body, mem[i].n);
    if (mem[i].n & 1) tb_buf_push(&b, "\n", 1);
  }
  int fd = open(archive, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  int e = 0;
  if (fd < 0) {
    e = errno;
  } else {
    if (tb_fs_write_all(fd, b.data, b.len) != 0) e = errno;
    close(fd);
  }
  tb_buf_free(&b);
  if (e) {
    tb_file_error(archive, tb_reason(e));
    return -1;
  }
  return 0;
}

int toolb_cmd_ar(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  int nops = argc - o.index;
  if (nops < 1) return tb_usage_msg("missing operand");
  const char *key = argv[o.index];
  if (!key[0] || !strchr("rdtxp", key[0]) || strspn(key + 1, "cv") != strlen(key + 1))
    return tb_usage("invalid argument: ", key);
  if (nops < 2) return tb_usage_msg("missing operand");
  char op = key[0];
  int verbose = strchr(key + 1, 'v') != NULL;
  const char *archive = argv[o.index + 1];
  char **names = argv + o.index + 2;
  int nn = nops - 2;
  char *data;
  size_t dlen;
  if (tb_fs_read_file(archive, &data, &dlen) != 0) {
    if (op != 'r' || errno != ENOENT) {
      tb_file_error(archive, tb_reason(errno));
      return 2;
    }
    data = dup_n("!<arch>\n", 8);
    dlen = 8;
  }
  int status = 0;
  if (parse(data, dlen) != 0) {
    tb_file_error(archive, "invalid input");
    status = 2;
    goto out;
  }
  if (op == 'r') {
    for (int k = 0; k < nn; k++) {
      const char *f = names[k];
      const char *slash = strrchr(f, '/');
      const char *mname = slash ? slash + 1 : f;
      if (strlen(mname) > 15) {
        tb_file_error(f, "name too long");
        status = 2;
        continue;
      }
      char *body;
      size_t bn;
      if (tb_fs_read_file(f, &body, &bn) != 0) {
        tb_file_error(f, tb_reason(errno));
        status = 2;
        continue;
      }
      size_t i = 0;
      while (i < nmem && strcmp(mem[i].name, mname) != 0) i++;
      if (i < nmem) {
        free(mem[i].body);
        mem[i].body = body;
        mem[i].n = bn;
      } else {
        add_member(dup_n(mname, strlen(mname)), body, bn);
      }
      if (verbose) {
        tb_out_str("a - ");
        tb_out_str(mname);
        tb_out_byte('\n');
      }
    }
    if (write_archive(archive) != 0) status = 2;
    goto out;
  }
  if (op == 'd') {
    for (int k = 0; k < nn; k++) {
      size_t i = 0;
      while (i < nmem && strcmp(mem[i].name, names[k]) != 0) i++;
      if (i == nmem) {
        tb_file_error(names[k], "not found");
        status = 2;
        continue;
      }
      free(mem[i].name);
      free(mem[i].body);
      memmove(mem + i, mem + i + 1, (nmem - i - 1) * sizeof *mem);
      nmem--;
      if (verbose) {
        tb_out_str("d - ");
        tb_out_str(names[k]);
        tb_out_byte('\n');
      }
    }
    if (write_archive(archive) != 0) status = 2;
    goto out;
  }
  /* With names: for each name in operand order, every member of that name. */
  size_t *chosen = tb_xrealloc(NULL, (nmem * (size_t)(nn ? nn : 1) + 1) * sizeof *chosen), nc = 0;
  if (nn) {
    for (int k = 0; k < nn; k++) {
      size_t before = nc;
      for (size_t i = 0; i < nmem; i++)
        if (strcmp(mem[i].name, names[k]) == 0) chosen[nc++] = i;
      if (nc == before) {
        tb_file_error(names[k], "not found");
        status = 2;
      }
    }
  } else {
    for (size_t i = 0; i < nmem; i++) chosen[nc++] = i;
  }
  for (size_t ci = 0; ci < nc; ci++) {
    member *m = &mem[chosen[ci]];
    if (op == 't') {
      if (verbose) {
        tb_out_str("rw-r--r-- 0/0 ");
        tb_out_u64(m->n);
        tb_out_byte(' ');
      }
      tb_out_str(m->name);
      tb_out_byte('\n');
    } else if (op == 'p') {
      tb_out_write(m->body, m->n);
    } else {
      int fd = open(m->name, O_WRONLY | O_CREAT | O_TRUNC, 0666);
      int e = 0;
      if (fd < 0) {
        e = errno;
      } else {
        if (tb_fs_write_all(fd, m->body, m->n) != 0) e = errno;
        close(fd);
      }
      if (e) {
        tb_file_error(m->name, tb_reason(e));
        status = 2;
        continue;
      }
      if (verbose) {
        tb_out_str("x - ");
        tb_out_str(m->name);
        tb_out_byte('\n');
      }
    }
  }
  free(chosen);
out:
  for (size_t i = 0; i < nmem; i++) {
    free(mem[i].name);
    free(mem[i].body);
  }
  free(mem);
  free(data);
  return status;
}
