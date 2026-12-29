#define _POSIX_C_SOURCE 200809L
#include "toolb/fsx.h"

#include <dirent.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "toolb/diag.h"

const char *tb_fs_type_name(mode_t mode) {
  if (S_ISREG(mode)) return "regular file";
  if (S_ISDIR(mode)) return "directory";
  if (S_ISLNK(mode)) return "symbolic link";
  if (S_ISFIFO(mode)) return "fifo";
  return "other";
}

void tb_fs_mode_string(mode_t mode, char out[11]) {
  char t = '?';
  if (S_ISREG(mode)) t = '-';
  else if (S_ISDIR(mode)) t = 'd';
  else if (S_ISLNK(mode)) t = 'l';
  else if (S_ISFIFO(mode)) t = 'p';
  out[0] = t;
  static const char letters[] = "rwxrwxrwx";
  for (int i = 0; i < 9; i++) out[1 + i] = (mode & (0400u >> i)) ? letters[i] : '-';
  out[10] = 0;
}

char *tb_fs_child(const char *parent, const char *name) {
  size_t a = strlen(parent), b = strlen(name);
  int slash = !(a > 0 && parent[a - 1] == '/');
  char *p = tb_xrealloc(NULL, a + (size_t)slash + b + 1);
  memcpy(p, parent, a);
  if (slash) p[a] = '/';
  memcpy(p + a + (size_t)slash, name, b + 1);
  return p;
}

int tb_fs_stat_report(const char *path, struct stat *st, int follow) {
  int rc = follow ? stat(path, st) : lstat(path, st);
  if (rc != 0) {
    tb_file_error(path, tb_reason(errno));
    return -1;
  }
  return 0;
}

char *tb_fs_readlink(const char *path) {
  size_t cap = 256;
  char *buf = NULL;
  for (;;) {
    buf = tb_xrealloc(buf, cap);
    ssize_t n = readlink(path, buf, cap);
    if (n < 0) {
      int e = errno;
      free(buf);
      errno = e;
      return NULL;
    }
    if ((size_t)n < cap) {
      buf[n] = 0;
      return buf;
    }
    cap *= 2;
  }
}

static int name_cmp(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

int tb_fs_list_dir(const char *path, tb_fs_list *out) {
  out->names = NULL;
  out->count = 0;
  DIR *d = opendir(path);
  if (!d) return -1;
  size_t cap = 0;
  for (;;) {
    errno = 0;
    struct dirent *e = readdir(d);
    if (!e) {
      if (errno) {
        int err = errno;
        closedir(d);
        tb_fs_list_free(out);
        errno = err;
        return -1;
      }
      break;
    }
    const char *n = e->d_name;
    if (n[0] == '.' && (n[1] == 0 || (n[1] == '.' && n[2] == 0))) continue;
    if (out->count == cap) {
      cap = cap ? cap * 2 : 16;
      out->names = tb_xrealloc(out->names, cap * sizeof *out->names);
    }
    size_t len = strlen(n);
    char *copy = tb_xrealloc(NULL, len + 1);
    memcpy(copy, n, len + 1);
    out->names[out->count++] = copy;
  }
  closedir(d);
  if (out->count > 1) qsort(out->names, out->count, sizeof *out->names, name_cmp);
  return 0;
}

int tb_fs_list_dir_report(const char *path, tb_fs_list *out) {
  if (tb_fs_list_dir(path, out) != 0) {
    tb_file_error(path, tb_reason(errno));
    return -1;
  }
  return 0;
}

void tb_fs_list_free(tb_fs_list *l) {
  for (size_t i = 0; i < l->count; i++) free(l->names[i]);
  free(l->names);
  l->names = NULL;
  l->count = 0;
}

/* ---------------------------------------------------------------- paths */

static char *dup_n(const char *s, size_t n) {
  char *p = tb_xrealloc(NULL, n + 1);
  memcpy(p, s, n);
  p[n] = 0;
  return p;
}

char *tb_fs_getcwd(void) {
  size_t cap = 256;
  char *buf = NULL;
  for (;;) {
    buf = tb_xrealloc(buf, cap);
    if (getcwd(buf, cap)) return buf;
    if (errno != ERANGE) {
      int e = errno;
      free(buf);
      errno = e;
      return NULL;
    }
    cap *= 2;
  }
}

char *tb_fs_last_component(const char *path) {
  size_t n = strlen(path);
  while (n > 0 && path[n - 1] == '/') n--;
  if (n == 0) return dup_n(path[0] ? "/" : "", path[0] ? 1 : 0);
  size_t start = n;
  while (start > 0 && path[start - 1] != '/') start--;
  return dup_n(path + start, n - start);
}

int tb_fs_is_dir(const char *path) {
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

/* Resolution state: a stack of components (popped first = next) and markers
 * that record a link's resolved target when popped; links seen so far. */
typedef struct {
  char *s;
  int marker;
} rp_part;

typedef struct {
  char *link;
  char *resolved; /* NULL while the link is being resolved */
} rp_seen;

typedef struct {
  rp_part *stack;
  size_t n, cap;
  rp_seen *seen;
  size_t nseen;
} rp_state;

static void rp_push(rp_state *r, char *s, int marker) {
  if (r->n == r->cap) {
    r->cap = r->cap ? r->cap * 2 : 32;
    r->stack = tb_xrealloc(r->stack, r->cap * sizeof *r->stack);
  }
  r->stack[r->n].s = s;
  r->stack[r->n].marker = marker;
  r->n++;
}

/* Pushes the '/'-separated parts of s, the first on top; returns how many. */
static size_t rp_push_parts(rp_state *r, const char *s) {
  size_t len = strlen(s), count = 1;
  for (size_t i = 0; i < len; i++)
    if (s[i] == '/') count++;
  size_t end = len;
  for (size_t k = 0; k < count; k++) {
    size_t start = end;
    while (start > 0 && s[start - 1] != '/') start--;
    rp_push(r, dup_n(s + start, end - start), 0);
    end = start > 0 ? start - 1 : 0;
  }
  return count;
}

static rp_seen *rp_find(rp_state *r, const char *link) {
  for (size_t k = 0; k < r->nseen; k++)
    if (strcmp(r->seen[k].link, link) == 0) return &r->seen[k];
  return NULL;
}

static void rp_free(rp_state *r) {
  for (size_t k = 0; k < r->n; k++) free(r->stack[k].s);
  for (size_t k = 0; k < r->nseen; k++) {
    free(r->seen[k].link);
    free(r->seen[k].resolved);
  }
  free(r->stack);
  free(r->seen);
}

static char *rp_resolve(rp_state *r, const char *op, int strict, int *err) {
  char *path = op[0] == '/' ? dup_n("/", 1) : tb_fs_getcwd();
  if (!path) {
    *err = errno;
    return NULL;
  }
  size_t remaining = rp_push_parts(r, op);
  while (remaining) {
    rp_part pt = r->stack[--r->n];
    if (pt.marker) {
      rp_seen *sn = rp_find(r, pt.s);
      free(sn->resolved);
      sn->resolved = dup_n(path, strlen(path));
      free(pt.s);
      continue;
    }
    remaining--;
    char *name = pt.s;
    if (name[0] == 0 || strcmp(name, ".") == 0) {
      free(name);
      continue;
    }
    if (strcmp(name, "..") == 0) {
      char *slash = strrchr(path, '/');
      if (slash == path) slash[1] = 0;
      else *slash = 0;
      free(name);
      continue;
    }
    size_t pl = strlen(path), nl = strlen(name);
    int root = strcmp(path, "/") == 0;
    char *newpath = tb_xrealloc(NULL, pl + nl + 2);
    memcpy(newpath, path, pl);
    if (!root) newpath[pl++] = '/';
    memcpy(newpath + pl, name, nl + 1);
    free(name);
    struct stat st;
    char *target = NULL;
    if (lstat(newpath, &st) != 0) {
      if (strict) {
        *err = errno;
        goto fail;
      }
    } else if (!S_ISLNK(st.st_mode)) {
      if (strict && remaining && !S_ISDIR(st.st_mode)) {
        *err = ENOTDIR;
        goto fail;
      }
    } else {
      rp_seen *sn = rp_find(r, newpath);
      if (sn && sn->resolved) {
        free(path);
        path = dup_n(sn->resolved, strlen(sn->resolved));
        free(newpath);
        continue;
      }
      if (sn) {
        /* A loop: stat reports it (ELOOP). */
        if (strict && stat(newpath, &st) != 0) {
          *err = errno;
          goto fail;
        }
      } else {
        target = tb_fs_readlink(newpath);
        if (!target && strict) {
          *err = errno;
          goto fail;
        }
      }
    }
    if (!target) {
      free(path);
      path = newpath;
      continue;
    }
    if (target[0] == '/') {
      free(path);
      path = dup_n("/", 1);
    }
    r->seen = tb_xrealloc(r->seen, (r->nseen + 1) * sizeof *r->seen);
    r->seen[r->nseen].link = newpath;
    r->seen[r->nseen].resolved = NULL;
    r->nseen++;
    rp_push(r, dup_n(newpath, strlen(newpath)), 1);
    remaining += rp_push_parts(r, target);
    free(target);
    continue;
  fail:
    free(newpath);
    free(path);
    return NULL;
  }
  return path;
}

char *tb_fs_realpath(const char *path, int strict, int *err) {
  rp_state r = {0};
  *err = 0;
  char *res = rp_resolve(&r, path, strict, err);
  rp_free(&r);
  return res;
}

/* ---------------------------------------------------------------- modes */

int tb_fs_parse_mode(const char *s, tb_fs_mode *m) {
  m->octal = 0;
  m->value = 0;
  m->count = 0;
  m->clauses = NULL;
  size_t len = strlen(s);
  if (len >= 1 && len <= 4 && strspn(s, "01234567") == len) {
    mode_t v = 0;
    for (size_t i = 0; i < len; i++) v = (mode_t)(v * 8 + (mode_t)(s[i] - '0'));
    m->octal = 1;
    m->value = v;
    return 0;
  }
  const char *p = s;
  for (;;) {
    mode_t who = 0;
    for (;; p++) {
      if (*p == 'u') who |= 0700;
      else if (*p == 'g') who |= 0070;
      else if (*p == 'o') who |= 0007;
      else if (*p == 'a') who |= 0777;
      else break;
    }
    if (*p != '+' && *p != '-' && *p != '=') goto bad;
    tb_fs_mode_clause c;
    c.who = who ? who : 0777;
    c.op = *p++;
    c.perms = 0;
    for (; *p && *p != ','; p++) {
      if (*p == 'r') c.perms |= 1;
      else if (*p == 'w') c.perms |= 2;
      else if (*p == 'x') c.perms |= 4;
      else if (*p == 'X') c.perms |= 8;
      else goto bad;
    }
    m->clauses = tb_xrealloc(m->clauses, (m->count + 1) * sizeof *m->clauses);
    m->clauses[m->count++] = c;
    if (*p == 0) return 0;
    p++; /* ',' */
  }
bad:
  tb_fs_mode_free(m);
  return -1;
}

mode_t tb_fs_apply_mode(const tb_fs_mode *m, mode_t cur, int isdir) {
  if (m->octal) return m->value;
  mode_t v = cur;
  for (size_t i = 0; i < m->count; i++) {
    const tb_fs_mode_clause *c = &m->clauses[i];
    mode_t bits = 0;
    if (c->perms & 1) bits |= 0444;
    if (c->perms & 2) bits |= 0222;
    if (c->perms & 4) bits |= 0111;
    if ((c->perms & 8) && (isdir || (v & 0111))) bits |= 0111;
    bits &= c->who;
    if (c->op == '+') v |= bits;
    else if (c->op == '-') v &= (mode_t)~bits;
    else v = (mode_t)((v & (mode_t)~c->who) | bits);
  }
  return v;
}

void tb_fs_mode_free(tb_fs_mode *m) {
  free(m->clauses);
  m->clauses = NULL;
  m->count = 0;
}

/* ---------------------------------------------------------------- file data */

int tb_fs_write_all(int fd, const void *p, size_t n) {
  const char *c = p;
  while (n > 0) {
    ssize_t w = write(fd, c, n);
    if (w < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    c += w;
    n -= (size_t)w;
  }
  return 0;
}

int tb_fs_read_file(const char *path, char **data, size_t *n) {
  *data = NULL;
  *n = 0;
  int fd = strcmp(path, "-") == 0 ? 0 : open(path, O_RDONLY);
  if (fd < 0) return -1;
  size_t cap = 0, len = 0;
  char *buf = NULL;
  for (;;) {
    if (cap - len < 65536) {
      cap = cap ? cap * 2 : 65536;
      buf = tb_xrealloc(buf, cap);
    }
    ssize_t r = read(fd, buf + len, cap - len);
    if (r < 0) {
      if (errno == EINTR) continue;
      int e = errno;
      free(buf);
      if (fd != 0) close(fd);
      errno = e;
      return -1;
    }
    if (r == 0) break;
    len += (size_t)r;
  }
  if (fd != 0) close(fd);
  *data = buf;
  *n = len;
  return 0;
}

int tb_fs_put_file(const char *name, const void *p, size_t n) {
  int fd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if (fd < 0) {
    tb_file_error(name, tb_reason(errno));
    return -1;
  }
  int rc = 0;
  if (tb_fs_write_all(fd, p, n) != 0) {
    tb_file_error(name, tb_reason(errno));
    rc = -1;
  }
  close(fd);
  return rc;
}

/* ---------------------------------------------------------------- cp, mv, rm */

char **tb_fs_dest_pairs(int n, char **ops) {
  if (n < 2) {
    tb_usage_msg("missing operand");
    return NULL;
  }
  const char *dest = ops[n - 1];
  char **out = tb_xrealloc(NULL, (size_t)(n - 1) * sizeof *out);
  if (tb_fs_is_dir(dest)) {
    for (int i = 0; i < n - 1; i++) {
      char *last = tb_fs_last_component(ops[i]);
      out[i] = tb_fs_child(dest, last);
      free(last);
    }
    return out;
  }
  if (n > 2) {
    free(out);
    tb_file_error(dest, "Not a directory");
    return NULL;
  }
  out[0] = dup_n(dest, strlen(dest));
  return out;
}

void tb_fs_dest_free(char **dests, int n) {
  if (!dests) return;
  for (int i = 0; i < n; i++) free(dests[i]);
  free(dests);
}

static void report(const char *path, int err) { tb_file_error(path, tb_reason(err)); }

/* chmod and times of s onto dst; -1 after a diagnostic. */
static int set_attrs(const char *dst, const struct stat *s) {
  struct timespec ts[2];
  ts[0] = s->st_mtim;
  ts[1] = s->st_mtim;
  if (chmod(dst, s->st_mode & 07777) != 0 || utimensat(AT_FDCWD, dst, ts, 0) != 0) {
    report(dst, errno);
    return -1;
  }
  return 0;
}

int tb_fs_copy(const char *src, const char *dst, int rec, int keep) {
  struct stat s;
  if ((rec ? lstat(src, &s) : stat(src, &s)) != 0) {
    report(src, errno);
    return -1;
  }
  if (S_ISDIR(s.st_mode)) {
    if (!rec) {
      report(src, EISDIR);
      return -1;
    }
    int e1, e2;
    char *rs = tb_fs_realpath(src, 0, &e1);
    char *rd = tb_fs_realpath(dst, 0, &e2);
    int inside = 0;
    if (rs && rd) {
      size_t k = strlen(rs);
      while (k > 0 && rs[k - 1] == '/') k--;
      inside = strcmp(rs, rd) == 0 || (strncmp(rd, rs, k) == 0 && rd[k] == '/');
    }
    free(rs);
    free(rd);
    if (inside) {
      size_t a = strlen(src);
      static const char msg[] = ": cannot copy a directory into itself";
      char *line = tb_xrealloc(NULL, a + sizeof msg);
      memcpy(line, src, a);
      memcpy(line + a, msg, sizeof msg);
      tb_diag(line);
      free(line);
      return -1;
    }
    if (mkdir(dst, s.st_mode & 0777) != 0) {
      int e = errno;
      if (!(e == EEXIST && tb_fs_is_dir(dst))) {
        report(dst, e);
        return -1;
      }
    }
    int rc = 0;
    tb_fs_list l;
    if (tb_fs_list_dir_report(src, &l) != 0) {
      rc = -1;
    } else {
      for (size_t i = 0; i < l.count; i++) {
        char *cs = tb_fs_child(src, l.names[i]);
        char *cd = tb_fs_child(dst, l.names[i]);
        if (tb_fs_copy(cs, cd, rec, keep) != 0) rc = -1;
        free(cs);
        free(cd);
      }
      tb_fs_list_free(&l);
    }
    if (keep && set_attrs(dst, &s) != 0) rc = -1;
    return rc;
  }
  if (S_ISREG(s.st_mode)) {
    struct stat d;
    if (stat(dst, &d) == 0 && d.st_dev == s.st_dev && d.st_ino == s.st_ino) {
      tb_file_error(src, "same file");
      return -1;
    }
    char *data;
    size_t n;
    if (tb_fs_read_file(src, &data, &n) != 0) {
      report(src, errno);
      return -1;
    }
    int rc = tb_fs_put_file(dst, data, n);
    free(data);
    if (rc != 0) return -1;
    return keep ? set_attrs(dst, &s) : 0;
  }
  if (rec && S_ISLNK(s.st_mode)) {
    char *t = tb_fs_readlink(src);
    if (!t || symlink(t, dst) != 0) {
      report(dst, errno);
      free(t);
      return -1;
    }
    free(t);
    return 0;
  }
  if (rec && S_ISFIFO(s.st_mode)) {
    if (mkfifo(dst, 0666) != 0) {
      report(dst, errno);
      return -1;
    }
    return keep ? set_attrs(dst, &s) : 0;
  }
  report(src, EIO);
  return -1;
}

int tb_fs_remove_tree(const char *path, int force) {
  tb_fs_list l;
  if (tb_fs_list_dir_report(path, &l) != 0) return -1;
  int ok = 1;
  for (size_t i = 0; i < l.count; i++) {
    char *c = tb_fs_child(path, l.names[i]);
    struct stat s;
    if (lstat(c, &s) != 0) {
      if (!(force && errno == ENOENT)) {
        report(c, errno);
        ok = 0;
      }
    } else if (S_ISDIR(s.st_mode)) {
      if (tb_fs_remove_tree(c, force) != 0) ok = 0;
    } else if (unlink(c) != 0) {
      report(c, errno);
      ok = 0;
    }
    free(c);
  }
  tb_fs_list_free(&l);
  if (rmdir(path) != 0) {
    if (ok) report(path, errno);
    return -1;
  }
  return ok ? 0 : -1;
}
