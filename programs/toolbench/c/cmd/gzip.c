/* gzip [-c] [-d] [-k] [-f] [FILE]... (spec/full.md section 8) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "toolb/deflate.h"
#include "toolb/diag.h"
#include "toolb/digest.h"
#include "toolb/fsx.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

static uint32_t le32(const unsigned char *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Every member of a gzip stream (RFC 1952); 0 or -1 for invalid input. */
static int gz_decompress(const unsigned char *d, size_t n, tb_bytes *out) {
  if (n == 0) return -1;
  size_t pos = 0;
  while (pos < n) {
    if (n - pos < 10 || d[pos] != 0x1f || d[pos + 1] != 0x8b || d[pos + 2] != 8) return -1;
    unsigned flg = d[pos + 3];
    if (flg & 0xe0) return -1;
    size_t p = pos + 10;
    if (flg & 4) {
      if (p + 2 > n) return -1;
      p += 2 + (size_t)(d[p] | d[p + 1] << 8);
    }
    for (unsigned bit = 8; bit <= 16; bit *= 2) {
      if (!(flg & bit)) continue;
      if (p > n) return -1;
      const unsigned char *z = memchr(d + p, 0, n - p);
      if (!z) return -1;
      p = (size_t)(z - d) + 1;
    }
    if (flg & 2) p += 2;
    if (p > n) return -1;
    size_t start = out->len, used;
    if (tb_inflate(d + p, n - p, &used, out) != 0) return -1;
    size_t rest = n - p - used;
    if (rest < 8) return -1;
    const unsigned char *t = d + p + used;
    if (le32(t) != tb_crc32_update(0, out->data + start, out->len - start) ||
        le32(t + 4) != (uint32_t)(out->len - start))
      return -1;
    pos = p + used + 8;
  }
  return 0;
}

static int gz_compress(const unsigned char *d, size_t n, tb_bytes *out) {
  static const unsigned char header[10] = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff};
  if (tb_bytes_push(out, header, 10) != 0 || tb_deflate_fixed(d, n, out) != 0) return -1;
  uint32_t crc = tb_crc32_update(0, d, n), len = (uint32_t)n;
  unsigned char tail[8];
  for (int k = 0; k < 4; k++) {
    tail[k] = (unsigned char)(crc >> (8 * k));
    tail[4 + k] = (unsigned char)(len >> (8 * k));
  }
  return tb_bytes_push(out, tail, 8);
}

int toolb_cmd_gzip(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int decompress = 0, to_stdout = 0, keep = 0, force = 0, c;
  while ((c = tb_opts_next(&o, "cdkf")) != -1) {
    if (c == '?') return 2;
    if (c == 'c') to_stdout = 1;
    if (c == 'd') decompress = 1;
    if (c == 'k') keep = 1;
    if (c == 'f') force = 1;
  }
  char *dash[] = {"-"};
  char **ops = o.index < argc ? argv + o.index : dash;
  int nops = o.index < argc ? argc - o.index : 1;
  int status = 0;
  for (int k = 0; k < nops; k++) {
    const char *op = ops[k];
    int is_stdin = strcmp(op, "-") == 0;
    size_t oplen = strlen(op);
    if (!is_stdin && decompress && !to_stdout && !(oplen >= 3 && strcmp(op + oplen - 3, ".gz") == 0)) {
      tb_file_error(op, "unknown suffix");
      status = 2;
      continue;
    }
    struct stat st;
    char *data;
    size_t n;
    if (!is_stdin) {
      int fd = open(op, O_RDONLY);
      if (fd < 0 || fstat(fd, &st) != 0) {
        int e = errno;
        if (fd >= 0) close(fd);
        tb_file_error(op, tb_reason(e));
        status = 2;
        continue;
      }
      close(fd);
    }
    if (tb_fs_read_file(op, &data, &n) != 0) {
      tb_file_error(op, tb_reason(errno));
      status = 2;
      continue;
    }
    tb_bytes result = {0};
    int rc = decompress ? gz_decompress((const unsigned char *)data, n, &result)
                        : gz_compress((const unsigned char *)data, n, &result);
    free(data);
    if (rc != 0) {
      tb_bytes_free(&result);
      if (!decompress) return tb_usage_msg("out of memory");
      tb_file_error(op, "invalid input");
      status = 2;
      continue;
    }
    if (is_stdin || to_stdout) {
      tb_out_write(result.data, result.len);
      tb_bytes_free(&result);
      continue;
    }
    char *target = tb_xrealloc(NULL, oplen + 4);
    memcpy(target, op, oplen + 1);
    if (decompress) target[oplen - 3] = 0;
    else memcpy(target + oplen, ".gz", 4);
    struct stat ts;
    if (lstat(target, &ts) == 0 && !force) {
      tb_file_error(target, "File exists");
      status = 2;
    } else {
      int fd = open(target, O_WRONLY | O_CREAT | O_TRUNC, 0600);
      int e = 0;
      if (fd < 0) {
        e = errno;
      } else {
        if (tb_fs_write_all(fd, result.data, result.len) != 0 || fchmod(fd, st.st_mode & 07777) != 0) e = errno;
        close(fd);
        struct timespec tm[2];
        tm[0] = st.st_mtim;
        tm[1] = st.st_mtim;
        if (!e && utimensat(AT_FDCWD, target, tm, 0) != 0) e = errno;
      }
      if (e) {
        tb_file_error(target, tb_reason(e));
        status = 2;
      } else if (!keep && unlink(op) != 0) {
        tb_file_error(op, tb_reason(errno));
        status = 2;
      }
    }
    free(target);
    tb_bytes_free(&result);
  }
  return status;
}
