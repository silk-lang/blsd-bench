#define _POSIX_C_SOURCE 200809L
#include "toolb/stream.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "toolb/diag.h"

#define OUT_CAP 65536
static char out_buf[OUT_CAP];
static size_t out_len;

static void out_drain(const char *p, size_t n) {
  while (n > 0) {
    ssize_t w = write(1, p, n);
    if (w < 0) {
      if (errno == EINTR) continue;
      tb_diag("write error");
      _exit(2);
    }
    p += w;
    n -= (size_t)w;
  }
}

void tb_out_flush(void) {
  if (out_len) {
    out_drain(out_buf, out_len);
    out_len = 0;
  }
}

void tb_out_write(const void *p, size_t n) {
  if (n >= OUT_CAP) {
    tb_out_flush();
    out_drain(p, n);
    return;
  }
  if (out_len + n > OUT_CAP) tb_out_flush();
  memcpy(out_buf + out_len, p, n);
  out_len += n;
}

void tb_out_byte(int c) {
  if (out_len == OUT_CAP) tb_out_flush();
  out_buf[out_len++] = (char)c;
}

void tb_out_str(const char *s) { tb_out_write(s, strlen(s)); }

void tb_out_u64(uint64_t v) {
  char tmp[24];
  size_t n = 0;
  do {
    tmp[n++] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  while (n) tb_out_byte(tmp[--n]);
}

void tb_out_i64(int64_t v) {
  if (v < 0) {
    tb_out_byte('-');
    tb_out_u64(0 - (uint64_t)v);
  } else {
    tb_out_u64((uint64_t)v);
  }
}

void tb_out_repeat(int c, uint64_t n) {
  for (; n > 0; n--) tb_out_byte(c);
}

void tb_out_u64_pad(uint64_t v, uint64_t width) {
  uint64_t digits = 1;
  for (uint64_t t = v; t >= 10; t /= 10) digits++;
  if (width > digits) tb_out_repeat(' ', width - digits);
  tb_out_u64(v);
}

int tb_open_input(const char *operand) {
  if (operand[0] == '-' && operand[1] == 0) return 0;
  int fd;
  do {
    fd = open(operand, O_RDONLY);
  } while (fd < 0 && errno == EINTR);
  return fd;
}

void tb_close_input(int fd) {
  if (fd > 0) close(fd);
}

long tb_read(int fd, void *buf, size_t n) {
  for (;;) {
    ssize_t r = read(fd, buf, n);
    if (r < 0 && errno == EINTR) continue;
    return (long)r;
  }
}

void tb_buf_push(tb_buf *b, const void *p, size_t n) {
  if (b->len + n > b->cap) {
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->len + n) cap *= 2;
    b->data = tb_xrealloc(b->data, cap);
    b->cap = cap;
  }
  if (n) memcpy(b->data + b->len, p, n);
  b->len += n;
}

void tb_buf_free(tb_buf *b) {
  free(b->data);
  b->data = NULL;
  b->len = b->cap = 0;
}

int tb_read_all(int fd, tb_buf *b) {
  for (;;) {
    if (b->cap - b->len < 65536) {
      size_t cap = b->cap ? b->cap * 2 : 65536;
      while (cap - b->len < 65536) cap *= 2;
      b->data = tb_xrealloc(b->data, cap);
      b->cap = cap;
    }
    long r = tb_read(fd, b->data + b->len, b->cap - b->len);
    if (r < 0) return -1;
    if (r == 0) return 0;
    b->len += (size_t)r;
  }
}

int tb_read_operand(const char *operand, tb_buf *b) {
  size_t mark = b->len;
  int fd = tb_open_input(operand);
  if (fd < 0) {
    tb_file_error(operand, tb_reason(errno));
    return -1;
  }
  int rc = tb_read_all(fd, b);
  int err = errno;
  tb_close_input(fd);
  if (rc < 0) {
    b->len = mark;
    tb_file_error(operand, tb_reason(err));
    return -1;
  }
  return 0;
}
