/* Archive helpers shared by tar, ar and cpio (spec/full.md section 8). */
#define _POSIX_C_SOURCE 200809L
#include "toolb/archive.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/diag.h"
#include "toolb/fsx.h"

int tb_ar_unsafe_name(const char *name) {
  if (name[0] == '/') return 1;
  const char *p = name;
  for (;;) {
    const char *e = strchr(p, '/');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    if (len == 2 && p[0] == '.' && p[1] == '.') return 1;
    if (!e) return 0;
    p = e + 1;
  }
}

int tb_ar_parse_octal(const unsigned char *f, size_t n, uint64_t *out) {
  size_t i = 0;
  while (i < n && f[i] == ' ') i++;
  uint64_t v = 0;
  while (i < n && f[i] != 0 && f[i] != ' ') {
    if (f[i] < '0' || f[i] > '7') return -1;
    v = v * 8 + (uint64_t)(f[i] - '0');
    i++;
  }
  *out = v;
  return 0;
}

void tb_ar_put_octal(unsigned char *dst, size_t width, uint64_t v) {
  for (size_t k = width - 1; k > 0; k--) {
    dst[k - 1] = (unsigned char)('0' + (v & 7));
    v >>= 3;
  }
  dst[width - 1] = 0;
}

int tb_ar_tar_header(unsigned char h[512], const char *name, uint64_t mode, uint64_t size,
                     uint64_t mtime, char typ, const char *link) {
  size_t len = strlen(name), llen = strlen(link);
  size_t plen = 0; /* prefix length; the name proper follows a '/' */
  const char *shortname = name;
  if (len > 100) {
    size_t i = 0;
    for (; i < len; i++)
      if (name[i] == '/' && len - i - 1 <= 100) break;
    if (i == len || len - i - 1 < 1 || i > 155) return -1;
    plen = i;
    shortname = name + i + 1;
  }
  if (llen > 100) return -1;
  memset(h, 0, 512);
  memcpy(h, shortname, strlen(shortname));
  tb_ar_put_octal(h + 100, 8, mode);
  tb_ar_put_octal(h + 108, 8, 0);
  tb_ar_put_octal(h + 116, 8, 0);
  tb_ar_put_octal(h + 124, 12, size);
  tb_ar_put_octal(h + 136, 12, mtime);
  memset(h + 148, ' ', 8);
  h[156] = (unsigned char)typ;
  memcpy(h + 157, link, llen);
  memcpy(h + 257, "ustar", 6);
  memcpy(h + 263, "00", 2);
  tb_ar_put_octal(h + 329, 8, 0);
  tb_ar_put_octal(h + 337, 8, 0);
  memcpy(h + 345, name, plen);
  uint64_t sum = 0;
  for (int k = 0; k < 512; k++) sum += h[k];
  tb_ar_put_octal(h + 148, 7, sum);
  h[155] = ' ';
  return 0;
}

static char *cstr(const unsigned char *f, size_t n) {
  size_t k = 0;
  while (k < n && f[k]) k++;
  char *s = tb_xrealloc(NULL, k + 1);
  memcpy(s, f, k);
  s[k] = 0;
  return s;
}

int tb_ar_tar_next(const unsigned char *data, size_t n, size_t *pos, tb_ar_tar_member *m) {
  size_t p = *pos;
  if (p == n) return 0;
  if (n - p < 512) return -1;
  const unsigned char *h = data + p;
  int zero = 1;
  for (int k = 0; k < 512; k++)
    if (h[k]) {
      zero = 0;
      break;
    }
  if (zero) return 0;
  uint64_t stored, sum = 256;
  for (int k = 0; k < 148; k++) sum += h[k];
  for (int k = 156; k < 512; k++) sum += h[k];
  if (tb_ar_parse_octal(h + 148, 8, &stored) != 0 || stored != sum) return -1;
  if (tb_ar_parse_octal(h + 100, 8, &m->mode) != 0 || tb_ar_parse_octal(h + 124, 12, &m->size) != 0 ||
      tb_ar_parse_octal(h + 136, 12, &m->mtime) != 0)
    return -1;
  p += 512;
  uint64_t padded = m->size + ((512 - m->size % 512) % 512);
  if (padded > n - p) return -1;
  char *name = cstr(h, 100);
  if (memcmp(h + 257, "ustar", 6) == 0) {
    char *prefix = cstr(h + 345, 155);
    if (prefix[0]) {
      size_t a = strlen(prefix), b = strlen(name);
      char *full = tb_xrealloc(NULL, a + b + 2);
      memcpy(full, prefix, a);
      full[a] = '/';
      memcpy(full + a + 1, name, b + 1);
      free(name);
      name = full;
    }
    free(prefix);
  }
  m->name = name;
  m->link = cstr(h + 157, 100);
  m->typ = (char)h[156];
  m->body = data + p;
  *pos = p + (size_t)padded;
  return 1;
}

void tb_ar_tar_member_free(tb_ar_tar_member *m) {
  free(m->name);
  free(m->link);
  m->name = m->link = NULL;
}

/* Python's os.makedirs(name, 0o777, exist_ok=True); 0 or an errno value. */
static int path_exists(const char *p) {
  struct stat st;
  return stat(p, &st) == 0;
}

static char *dup_n(const char *s, size_t n) {
  char *p = tb_xrealloc(NULL, n + 1);
  memcpy(p, s, n);
  p[n] = 0;
  return p;
}

/* posixpath.split: head (trailing slashes removed unless all slashes) and
 * tail, both malloc'd. */
static void split_path(const char *p, char **head, char **tail) {
  size_t len = strlen(p), i = len;
  while (i > 0 && p[i - 1] != '/') i--;
  size_t h = i;
  size_t k = h;
  while (k > 0 && p[k - 1] == '/') k--;
  if (k > 0) h = k; /* not all slashes */
  *head = dup_n(p, h);
  *tail = dup_n(p + i, len - i);
}

static int makedirs(const char *name) {
  char *head, *tail;
  split_path(name, &head, &tail);
  if (!tail[0]) {
    char *h2, *t2;
    split_path(head, &h2, &t2);
    free(head);
    free(tail);
    head = h2;
    tail = t2;
  }
  if (head[0] && tail[0] && !path_exists(head)) {
    int e = makedirs(head); /* EEXIST (FileExistsError) is ignored */
    if (e != 0 && e != EEXIST) {
      free(head);
      free(tail);
      return e;
    }
    if (strcmp(tail, ".") == 0) {
      free(head);
      free(tail);
      return 0;
    }
  }
  free(head);
  free(tail);
  if (mkdir(name, 0777) != 0) {
    int e = errno;
    if (!tb_fs_is_dir(name)) return e;
  }
  return 0;
}

/* Removes an existing non-directory at path; 0 or an errno value. */
static int remove_nondir(const char *path) {
  size_t len = strlen(path), k = len;
  while (k > 0 && path[k - 1] == '/') k--;
  char *p = dup_n(path, k ? k : len);
  struct stat st;
  int rc = 0;
  if (lstat(p, &st) != 0) {
    if (errno != ENOENT) rc = errno;
  } else if (!S_ISDIR(st.st_mode) && unlink(p) != 0) {
    rc = errno;
  }
  free(p);
  return rc;
}

static int set_time(const char *path, int64_t mtime) {
  struct timespec ts[2];
  ts[0].tv_sec = (time_t)mtime;
  ts[0].tv_nsec = 0;
  ts[1] = ts[0];
  return utimensat(AT_FDCWD, path, ts, 0) == 0 ? 0 : errno;
}

int tb_ar_extract(const char *name, int kind, uint64_t mode, int64_t mtime, const void *data,
                  size_t n, const char *link, int make_parents, tb_ar_dirs *dirs) {
  if (make_parents) {
    size_t len = strlen(name);
    while (len > 0 && name[len - 1] == '/') len--;
    size_t k = len;
    while (k > 0 && name[k - 1] != '/') k--;
    if (k > 0) {
      char *parent = dup_n(name, k - 1);
      int e = parent[0] ? makedirs(parent) : 0;
      free(parent);
      if (e) return e;
    }
  }
  mode_t bits = (mode_t)(mode & 07777);
  if (kind == 'd') {
    if (mkdir(name, 0777) != 0) {
      int e = errno;
      if (e != EEXIST || !tb_fs_is_dir(name)) return e;
    }
    if (chmod(name, bits) != 0) return errno;
    if (dirs->count == dirs->cap) {
      dirs->cap = dirs->cap ? dirs->cap * 2 : 16;
      dirs->paths = tb_xrealloc(dirs->paths, dirs->cap * sizeof *dirs->paths);
      dirs->mtimes = tb_xrealloc(dirs->mtimes, dirs->cap * sizeof *dirs->mtimes);
    }
    dirs->paths[dirs->count] = dup_n(name, strlen(name));
    dirs->mtimes[dirs->count] = mtime;
    dirs->count++;
    return 0;
  }
  int e = remove_nondir(name);
  if (e) return e;
  if (kind == 'l') return symlink(link, name) == 0 ? 0 : errno;
  int fd = open(name, O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd < 0) return errno;
  e = 0;
  if (tb_fs_write_all(fd, data, n) != 0 || fchmod(fd, bits) != 0) e = errno;
  close(fd);
  if (e) return e;
  return set_time(name, mtime);
}

void tb_ar_finish_dirs(tb_ar_dirs *dirs) {
  for (size_t k = dirs->count; k > 0; k--) {
    (void)set_time(dirs->paths[k - 1], dirs->mtimes[k - 1]);
    free(dirs->paths[k - 1]);
  }
  free(dirs->paths);
  free(dirs->mtimes);
  dirs->paths = NULL;
  dirs->mtimes = NULL;
  dirs->count = dirs->cap = 0;
}
