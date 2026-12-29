#define _POSIX_C_SOURCE 200809L
#include "toolb/diag.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char PREFIX[] = "toolb: ";
static const char *command_name = "toolb";

void tb_diag_set_command(const char *name) { command_name = name; }

const char *tb_diag_command(void) { return command_name; }

/* Assembles one line and writes it with a single write(2). */
static void emit(const char *a, const char *b, const char *c, const char *d) {
  const char *parts[4] = {a, b, c, d};
  size_t total = sizeof PREFIX - 1 + 1;
  for (int i = 0; i < 4; i++)
    if (parts[i]) total += strlen(parts[i]);
  char stackbuf[512];
  char *line = total <= sizeof stackbuf ? stackbuf : malloc(total);
  if (!line) return;
  size_t n = sizeof PREFIX - 1;
  memcpy(line, PREFIX, n);
  for (int i = 0; i < 4; i++) {
    if (!parts[i]) continue;
    size_t k = strlen(parts[i]);
    memcpy(line + n, parts[i], k);
    n += k;
  }
  line[n++] = '\n';
  size_t off = 0;
  while (off < n) {
    ssize_t w = write(2, line + off, n - off);
    if (w < 0) {
      if (errno == EINTR) continue;
      break;
    }
    off += (size_t)w;
  }
  if (line != stackbuf) free(line);
}

void tb_diag_plain(const char *text) { emit(text, NULL, NULL, NULL); }

void tb_diag(const char *text) { emit(command_name, ": ", text, NULL); }

int tb_usage(const char *what, const char *arg) {
  emit(command_name, ": ", what, arg);
  return 2;
}

int tb_usage_msg(const char *msg) { return tb_usage(msg, NULL); }

void tb_file_error(const char *operand, const char *reason) {
  /* "CMD: OPERAND: REASON" assembled in two steps to stay within emit's parts. */
  size_t a = strlen(operand), b = strlen(reason);
  char *tail = malloc(a + b + 3);
  if (!tail) return;
  memcpy(tail, operand, a);
  memcpy(tail + a, ": ", 2);
  memcpy(tail + a + 2, reason, b + 1);
  emit(command_name, ": ", tail, NULL);
  free(tail);
}

const char *tb_reason(int err) {
  switch (err) {
  case ENOENT: return "No such file or directory";
  case ENOTDIR: return "Not a directory";
  case EISDIR: return "Is a directory";
  case EACCES:
  case EPERM: return "Permission denied";
  case EEXIST: return "File exists";
  case ENOTEMPTY: return "Directory not empty";
  default: return "Input/output error";
  }
}

void *tb_xrealloc(void *p, size_t n) {
  void *q = realloc(p, n ? n : 1);
  if (!q) {
    tb_diag("out of memory");
    exit(2);
  }
  return q;
}
