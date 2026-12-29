/* tar -c|-t|-x [-v] [-f ARCHIVE] [-C DIR] [PATH]... (spec/full.md section 8) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/archive.h"
#include "toolb/diag.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static int status;
static int verbose;
static tb_buf blob;

static void err_raw(const char *s) {
  size_t n = strlen(s);
  char *line = tb_xrealloc(NULL, n + 1);
  memcpy(line, s, n);
  line[n] = '\n';
  (void)tb_fs_write_all(2, line, n + 1);
  free(line);
}

static void add(const char *path) {
  struct stat st;
  if (lstat(path, &st) != 0) {
    tb_file_error(path, tb_reason(errno));
    status = 2;
    return;
  }
  char *body = NULL, *link = NULL, *name;
  size_t blen = 0;
  char typ;
  size_t plen = strlen(path);
  if (S_ISDIR(st.st_mode)) {
    typ = '5';
    int slash = plen > 0 && path[plen - 1] == '/';
    name = tb_xrealloc(NULL, plen + 2);
    memcpy(name, path, plen);
    if (!slash) name[plen++] = '/';
    name[plen] = 0;
  } else {
    name = tb_xrealloc(NULL, plen + 1);
    memcpy(name, path, plen + 1);
    if (S_ISLNK(st.st_mode)) {
      typ = '2';
      link = tb_fs_readlink(path);
      if (!link) {
        tb_file_error(path, tb_reason(errno));
        status = 2;
        free(name);
        return;
      }
    } else if (S_ISREG(st.st_mode)) {
      typ = '0';
      if (tb_fs_read_file(path, &body, &blen) != 0) {
        tb_file_error(path, tb_reason(errno));
        status = 2;
        free(name);
        return;
      }
    } else {
      tb_file_error(path, tb_reason(EIO));
      status = 2;
      free(name);
      return;
    }
  }
  unsigned char h[512];
  if (tb_ar_tar_header(h, name, st.st_mode & 07777, blen, (uint64_t)st.st_mtime, typ, link ? link : "") != 0) {
    tb_file_error(path, "name too long");
    status = 2;
  } else {
    static const unsigned char zeros[512];
    tb_buf_push(&blob, h, 512);
    tb_buf_push(&blob, body, blen);
    tb_buf_push(&blob, zeros, (512 - blen % 512) % 512);
    if (verbose) err_raw(name);
  }
  free(body);
  free(link);
  free(name);
  if (typ == '5') {
    tb_fs_list l;
    if (tb_fs_list_dir_report(path, &l) != 0) {
      status = 2;
      return;
    }
    for (size_t i = 0; i < l.count; i++) {
      char *c = tb_fs_child(path, l.names[i]);
      add(c);
      free(c);
    }
    tb_fs_list_free(&l);
  }
}

static int enter_dir(const char *d) {
  if (d && chdir(d) != 0) {
    tb_file_error(d, tb_reason(errno));
    return -1;
  }
  return 0;
}

static int create(const char *archive, const char *cdir, char **paths, int n) {
  int fd = -1;
  if (strcmp(archive, "-") != 0) {
    fd = open(archive, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
      tb_file_error(archive, tb_reason(errno));
      return 2;
    }
  }
  if (enter_dir(cdir) != 0) {
    if (fd >= 0) close(fd);
    return 2;
  }
  for (int i = 0; i < n; i++) add(paths[i]);
  static const unsigned char zeros[10240];
  tb_buf_push(&blob, zeros, 1024);
  tb_buf_push(&blob, zeros, (10240 - blob.len % 10240) % 10240);
  if (fd < 0) {
    tb_out_write(blob.data, blob.len);
  } else {
    int rc = tb_fs_write_all(fd, blob.data, blob.len);
    int e = errno;
    close(fd);
    if (rc != 0) {
      tb_file_error(archive, tb_reason(e));
      status = 2;
    }
  }
  tb_buf_free(&blob);
  return status;
}

/* Name without trailing slashes equals p or starts with p + "/". */
static int selects(const char *name, size_t nlen, const char *p, size_t plen) {
  return nlen >= plen && memcmp(name, p, plen) == 0 && (nlen == plen || name[plen] == '/');
}

int toolb_cmd_tar(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int mc = 0, mt = 0, mx = 0, c;
  const char *archive = "-", *cdir = NULL;
  verbose = 0;
  while ((c = tb_opts_next(&o, "ctxvf:C:")) != -1) {
    if (c == '?') return 2;
    if (c == 'c') mc = 1;
    if (c == 't') mt = 1;
    if (c == 'x') mx = 1;
    if (c == 'v') verbose = 1;
    if (c == 'f') archive = o.arg;
    if (c == 'C') cdir = o.arg;
  }
  if (mc + mt + mx > 1) return tb_usage_msg("conflicting options");
  if (mc + mt + mx == 0) return tb_usage_msg("missing option");
  int nops = argc - o.index;
  char **ops = argv + o.index;
  status = 0;
  if (mc) {
    if (nops < 1) return tb_usage_msg("missing operand");
    return create(archive, cdir, ops, nops);
  }
  tb_buf data = {0};
  if (tb_read_operand(archive, &data) != 0) return 2;
  if (enter_dir(cdir) != 0) {
    tb_buf_free(&data);
    return 2;
  }
  size_t *plens = tb_xrealloc(NULL, ((size_t)nops + 1) * sizeof *plens);
  unsigned char *matched = calloc((size_t)nops + 1, 1);
  if (!matched) return 2;
  for (int k = 0; k < nops; k++) {
    size_t l = strlen(ops[k]);
    while (l > 0 && ops[k][l - 1] == '/') l--;
    plens[k] = l;
  }
  tb_ar_dirs dirs = {0};
  size_t pos = 0;
  tb_ar_tar_member m;
  int rc;
  while ((rc = tb_ar_tar_next((const unsigned char *)data.data, data.len, &pos, &m)) == 1) {
    int kind = m.typ == '0' || m.typ == 0 ? 'f' : m.typ == '5' ? 'd' : m.typ == '2' ? 'l' : 0;
    int sel = 1;
    if (kind && nops) {
      size_t nl = strlen(m.name);
      while (nl > 0 && m.name[nl - 1] == '/') nl--;
      sel = 0;
      for (int k = 0; k < nops; k++)
        if (selects(m.name, nl, ops[k], plens[k])) {
          matched[k] = 1;
          sel = 1;
        }
    }
    if (!kind || !sel) {
      tb_ar_tar_member_free(&m);
      continue;
    }
    if (mt) {
      if (verbose) {
        char ms[11];
        tb_fs_mode_string((mode_t)(m.mode & 0777), ms);
        ms[0] = kind == 'f' ? '-' : kind == 'd' ? 'd' : 'l';
        tb_out_str(ms);
        tb_out_byte(' ');
        tb_out_u64(m.size);
        tb_out_byte(' ');
        tb_out_str(m.name);
        if (kind == 'l') {
          tb_out_str(" -> ");
          tb_out_str(m.link);
        }
        tb_out_byte('\n');
      } else {
        tb_out_str(m.name);
        tb_out_byte('\n');
      }
    } else if (tb_ar_unsafe_name(m.name)) {
      tb_file_error(m.name, "unsafe path");
      status = 2;
    } else {
      int e = tb_ar_extract(m.name, kind, m.mode, (int64_t)m.mtime, m.body, (size_t)m.size, m.link, 1, &dirs);
      if (e) {
        tb_file_error(m.name, tb_reason(e));
        status = 2;
      } else if (verbose) {
        err_raw(m.name);
      }
    }
    tb_ar_tar_member_free(&m);
  }
  tb_ar_finish_dirs(&dirs);
  if (rc < 0) {
    tb_file_error(archive, "invalid input");
    status = 2;
  } else {
    for (int k = 0; k < nops; k++)
      if (!matched[k]) {
        tb_file_error(ops[k], "not found");
        status = 2;
      }
  }
  free(plens);
  free(matched);
  tb_buf_free(&data);
  return status;
}
