#ifndef TOOLB_STREAM_H
#define TOOLB_STREAM_H
#include <stddef.h>
#include <stdint.h>

/* Buffered standard output. A write failure other than a broken pipe
 * (which kills the process with SIGPIPE) prints "write error" and exits 2. */
void tb_out_write(const void *p, size_t n);
void tb_out_byte(int c);
void tb_out_str(const char *s);
void tb_out_u64(uint64_t v);
/* v in decimal, right-aligned with spaces to width columns (wider in full). */
void tb_out_u64_pad(uint64_t v, uint64_t width);
/* Signed decimal. */
void tb_out_i64(int64_t v);
/* n copies of byte c. */
void tb_out_repeat(int c, uint64_t n);
void tb_out_flush(void);

/* Inputs: "-" is standard input (fd 0). Returns an fd or -1 with errno. */
int tb_open_input(const char *operand);
void tb_close_input(int fd);
/* read(2) retrying EINTR; -1 with errno on failure. */
long tb_read(int fd, void *buf, size_t n);

/* A growable byte buffer. */
typedef struct {
  char *data;
  size_t len, cap;
} tb_buf;
void tb_buf_push(tb_buf *b, const void *p, size_t n);
void tb_buf_free(tb_buf *b);
/* Reads fd to end into b; 0 or -1 with errno. */
int tb_read_all(int fd, tb_buf *b);
/* Opens operand, appends its whole contents to b and closes it. On failure
 * prints the file diagnostic, restores b->len and returns -1; else 0. */
int tb_read_operand(const char *operand, tb_buf *b);

#endif
