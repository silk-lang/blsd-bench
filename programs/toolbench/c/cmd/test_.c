/* test EXPRESSION (spec/standard.md): POSIX evaluation by argument count. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

#include "toolb/diag.h"
#include "toolb/numconv.h"

/* Evaluation result: 1 true, 0 false, -1 error (diagnostic printed). */

static int eq(const char *a, const char *b) { return strcmp(a, b) == 0; }

static int is_unary(const char *s) {
  static const char *const U[] = {"-e", "-f", "-d", "-h", "-L", "-p", "-s", "-n", "-z"};
  for (size_t k = 0; k < sizeof U / sizeof U[0]; k++)
    if (eq(s, U[k])) return 1;
  return 0;
}

static int is_binary(const char *s) {
  static const char *const B[] = {"=", "!=", "-eq", "-ne", "-lt", "-le", "-gt", "-ge"};
  for (size_t k = 0; k < sizeof B / sizeof B[0]; k++)
    if (eq(s, B[k])) return 1;
  return 0;
}

static int unary(const char *op, const char *x) {
  if (eq(op, "-n")) return x[0] != 0;
  if (eq(op, "-z")) return x[0] == 0;
  struct stat st;
  if (eq(op, "-h") || eq(op, "-L")) return lstat(x, &st) == 0 && S_ISLNK(st.st_mode);
  if (stat(x, &st) != 0) return 0;
  switch (op[1]) {
  case 'e': return 1;
  case 'f': return S_ISREG(st.st_mode);
  case 'd': return S_ISDIR(st.st_mode);
  case 'p': return S_ISFIFO(st.st_mode);
  default: return st.st_size > 0;
  }
}

static int binary(const char *x, const char *op, const char *y) {
  if (eq(op, "=")) return eq(x, y);
  if (eq(op, "!=")) return !eq(x, y);
  int64_t a, b;
  if (tb_parse_int(x, &a) != 0) return tb_usage("invalid number: ", x), -1;
  if (tb_parse_int(y, &b) != 0) return tb_usage("invalid number: ", y), -1;
  if (eq(op, "-eq")) return a == b;
  if (eq(op, "-ne")) return a != b;
  if (eq(op, "-lt")) return a < b;
  if (eq(op, "-le")) return a <= b;
  if (eq(op, "-gt")) return a > b;
  return a >= b;
}

static int negate(int r) { return r < 0 ? r : !r; }

static int ev(char **a, int n) {
  switch (n) {
  case 0: return 0;
  case 1: return a[0][0] != 0;
  case 2:
    if (eq(a[0], "!")) return negate(ev(a + 1, 1));
    if (is_unary(a[0])) return unary(a[0], a[1]);
    tb_usage("invalid argument: ", a[0]);
    return -1;
  case 3:
    if (is_binary(a[1])) return binary(a[0], a[1], a[2]);
    if (eq(a[0], "!")) return negate(ev(a + 1, 2));
    if (eq(a[0], "(") && eq(a[2], ")")) return ev(a + 1, 1);
    tb_usage("invalid argument: ", a[1]);
    return -1;
  case 4:
    if (eq(a[0], "!")) return negate(ev(a + 1, 3));
    if (eq(a[0], "(") && eq(a[3], ")")) return ev(a + 1, 2);
    tb_usage("invalid argument: ", a[0]);
    return -1;
  default:
    tb_usage("extra operand: ", a[4]);
    return -1;
  }
}

int toolb_cmd_test(int argc, char **argv) {
  int r = ev(argv + 1, argc - 1);
  return r < 0 ? 2 : r ? 0 : 1;
}
