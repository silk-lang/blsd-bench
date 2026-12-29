/* sha256sum [-c] [FILE]... (spec/full.md section 4): SHA-256 digests. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/digest.h"
#include "toolb/lines.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

#define ALG tb_hash_sha256

/* Lowercase hex digest of operand's contents into hex (2 * size + 1 bytes);
 * 0, or -1 with errno. */
static int hash_operand(const char *operand, char *hex) {
  int fd = tb_open_input(operand);
  if (fd < 0) return -1;
  tb_hash_ctx ctx;
  ALG.init(&ctx);
  static unsigned char buf[65536];
  for (;;) {
    long r = tb_read(fd, buf, sizeof buf);
    if (r < 0) {
      int e = errno;
      tb_close_input(fd);
      errno = e;
      return -1;
    }
    if (r == 0) break;
    ALG.update(&ctx, buf, (size_t)r);
  }
  tb_close_input(fd);
  unsigned char d[64];
  ALG.final(&ctx, d);
  static const char digits[] = "0123456789abcdef";
  for (size_t i = 0; i < ALG.size; i++) {
    hex[2 * i] = digits[d[i] >> 4];
    hex[2 * i + 1] = digits[d[i] & 15];
  }
  hex[2 * ALG.size] = 0;
  return 0;
}

/* Writes the optional "\" prefix and the (escaped) name. */
static void put_name_prefix(const char *name, size_t n) {
  if (memchr(name, '\\', n) || memchr(name, '\n', n)) tb_out_byte('\\');
}

static void put_name(const char *name, size_t n) {
  int esc = memchr(name, '\\', n) || memchr(name, '\n', n);
  for (size_t i = 0; i < n; i++) {
    if (esc && name[i] == '\\') tb_out_str("\\\\");
    else if (esc && name[i] == '\n') tb_out_str("\\n");
    else tb_out_byte((unsigned char)name[i]);
  }
}

static int is_hex(int c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* Parses one checksum line (content without LF): the digest (lowercased)
 * into want and the malloc'd name; 0, or -1 when improperly formatted. */
static int parse_line(const char *line, size_t n, char *want, char **name, size_t *namelen) {
  size_t hexlen = 2 * ALG.size;
  int esc = n > 0 && line[0] == '\\';
  const char *s = line + esc;
  size_t len = n - (size_t)esc;
  if (len < hexlen + 3) return -1;
  for (size_t i = 0; i < hexlen; i++) {
    if (!is_hex((unsigned char)s[i])) return -1;
    char c = s[i];
    want[i] = c >= 'A' && c <= 'F' ? (char)(c - 'A' + 'a') : c;
  }
  want[hexlen] = 0;
  if (!(s[hexlen] == ' ' && (s[hexlen + 1] == ' ' || s[hexlen + 1] == '*'))) return -1;
  const char *nm = s + hexlen + 2;
  size_t nl = len - hexlen - 2;
  char *out = tb_xrealloc(NULL, nl + 1);
  size_t k = 0;
  for (size_t i = 0; i < nl; i++) {
    if (esc && nm[i] == '\\') {
      if (i + 1 < nl && nm[i + 1] == '\\') out[k++] = '\\';
      else if (i + 1 < nl && nm[i + 1] == 'n') out[k++] = '\n';
      else {
        free(out);
        return -1;
      }
      i++;
    } else {
      out[k++] = nm[i];
    }
  }
  if (esc && k == 0) {
    free(out);
    return -1;
  }
  out[k] = 0;
  *name = out;
  *namelen = k;
  return 0;
}

static void warn(const char *what, size_t count, const char *one, const char *many, const char *tail) {
  char num[32];
  size_t k = 0;
  char rev[32];
  size_t r = 0;
  do {
    rev[r++] = (char)('0' + count % 10);
    count /= 10;
  } while (count);
  while (r) num[k++] = rev[--r];
  num[k] = 0;
  size_t total = strlen(what) + k + 1 + strlen(many) + strlen(tail) + 1;
  char *msg = tb_xrealloc(NULL, total);
  strcpy(msg, what);
  strcat(msg, num);
  strcat(msg, " ");
  strcat(msg, strcmp(num, "1") == 0 ? one : many);
  strcat(msg, tail);
  tb_diag(msg);
  free(msg);
}

static int check_list(const char *op) {
  tb_buf text = {0};
  if (tb_read_operand(op, &text) != 0) return 2;
  size_t pos = 0, bad = 0, unread = 0, mismatched = 0, good = 0;
  const char *p;
  size_t n;
  char want[129], got[129];
  while (tb_split_next(text.data, text.len, &pos, &p, &n)) {
    char *name;
    size_t nl;
    if (parse_line(p, tb_line_content(p, n), want, &name, &nl) != 0) {
      bad++;
      continue;
    }
    good++;
    if (hash_operand(name, got) != 0) {
      tb_file_error(name, tb_reason(errno));
      put_name_prefix(name, nl);
      put_name(name, nl);
      tb_out_str(": FAILED open or read\n");
      unread++;
    } else {
      put_name_prefix(name, nl);
      put_name(name, nl);
      if (strcmp(got, want) == 0) {
        tb_out_str(": OK\n");
      } else {
        tb_out_str(": FAILED\n");
        mismatched++;
      }
    }
    free(name);
  }
  tb_buf_free(&text);
  if (good == 0) {
    tb_file_error(op, "no properly formatted checksum lines found");
    return 1;
  }
  if (bad) warn("WARNING: ", bad, "line is", "lines are", " improperly formatted");
  if (unread) warn("WARNING: ", unread, "listed file", "listed files", " could not be read");
  if (mismatched) warn("WARNING: ", mismatched, "computed checksum", "computed checksums", " did NOT match");
  return unread || mismatched ? 1 : 0;
}

int toolb_cmd_sha256sum(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  int check = 0, c;
  while ((c = tb_opts_next(&o, "c")) != -1) {
    if (c == '?') return 2;
    check = 1;
  }
  char *dash[] = {"-"};
  char **ops = o.index < argc ? argv + o.index : dash;
  int nops = o.index < argc ? argc - o.index : 1;
  int status = 0;
  for (int k = 0; k < nops; k++) {
    const char *op = ops[k];
    if (check) {
      int s = check_list(op);
      if (s > status) status = s;
      continue;
    }
    char hex[129];
    if (hash_operand(op, hex) != 0) {
      tb_file_error(op, tb_reason(errno));
      status = 2;
      continue;
    }
    size_t n = strlen(op);
    put_name_prefix(op, n);
    tb_out_str(hex);
    tb_out_str("  ");
    put_name(op, n);
    tb_out_byte('\n');
  }
  return status;
}
