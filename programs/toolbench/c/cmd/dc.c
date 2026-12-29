/* dc [FILE]... (spec/full.md section 6): signed 64-bit stack calculator. */
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "toolb/diag.h"
#include "toolb/opts.h"
#include "toolb/stream.h"

/* The inputs as one byte stream; each operand is read when reached. */
static char **ops;
static int nops, next_op;
static tb_buf cur;
static size_t cur_pos;
static int file_failed;

static int peek(void) {
  while (cur_pos >= cur.len) {
    if (next_op >= nops) return -1;
    cur.len = 0;
    cur_pos = 0;
    if (tb_read_operand(ops[next_op++], &cur) != 0) file_failed = 1;
  }
  return (unsigned char)cur.data[cur_pos];
}

static int next(void) {
  int c = peek();
  if (c >= 0) cur_pos++;
  return c;
}

static int64_t *stack;
static size_t depth, cap;
static int64_t regs[256];
static int had_error;

static void push(int64_t v) {
  if (depth == cap) {
    cap = cap ? cap * 2 : 64;
    stack = tb_xrealloc(stack, cap * sizeof *stack);
  }
  stack[depth++] = v;
}

static void err(const char *msg) {
  tb_diag(msg);
  had_error = 1;
}

static void unknown(int c) {
  char s[2] = {(char)c, 0};
  tb_usage("unknown command: ", s);
  had_error = 1;
}

static uint64_t mag(int64_t v) { return v < 0 ? (uint64_t)0 - (uint64_t)v : (uint64_t)v; }

/* Signed result of magnitude m and sign neg; 0 or -1 on overflow. */
static int from_mag(uint64_t m, int neg, int64_t *out) {
  if (neg) {
    if (m > (UINT64_C(1) << 63)) return -1;
    *out = m == (UINT64_C(1) << 63) ? INT64_MIN : -(int64_t)m;
  } else {
    if (m > (uint64_t)INT64_MAX) return -1;
    *out = (int64_t)m;
  }
  return 0;
}

/* a OP b; 0, or -1 for overflow. */
static int binop(int op, int64_t a, int64_t b, int64_t *r) {
  switch (op) {
  case '+':
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) return -1;
    *r = a + b;
    return 0;
  case '-':
    if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b)) return -1;
    *r = a - b;
    return 0;
  case '*': {
    uint64_t x = mag(a), y = mag(b);
    if (x != 0 && y > UINT64_MAX / x) return -1;
    return from_mag(x * y, (a < 0) != (b < 0) && x * y != 0, r);
  }
  case '/':
    if (a == INT64_MIN && b == -1) return -1;
    *r = a / b;
    return 0;
  case '%':
    *r = b == -1 ? 0 : a % b;
    return 0;
  default: /* '^', b >= 0 */
    if (a == 0 || a == 1 || a == -1) {
      *r = b == 0 ? 1 : a != -1 ? a : (b % 2 == 0 ? 1 : -1);
      return 0;
    }
    if (b > 64) return -1;
    {
      uint64_t x = mag(a), m = 1;
      for (int64_t k = 0; k < b; k++) {
        if (m > (UINT64_C(1) << 63) / x) return -1;
        m *= x;
      }
      return from_mag(m, a < 0 && b % 2 == 1, r);
    }
  }
}

static int64_t isqrt64(int64_t v) {
  uint64_t n = (uint64_t)v, lo = 0, hi = 3037000500u; /* > sqrt(2^63) */
  while (lo < hi) {
    uint64_t mid = lo + (hi - lo + 1) / 2;
    if (mid * mid <= n) lo = mid;
    else hi = mid - 1;
  }
  return (int64_t)lo;
}

int toolb_cmd_dc(int argc, char **argv) {
  tb_opts o;
  tb_opts_init(&o, argc, argv);
  if (tb_opts_next(&o, "") != -1) return 2;
  static char *dash[] = {"-"};
  ops = o.index < argc ? argv + o.index : dash;
  nops = o.index < argc ? argc - o.index : 1;
  for (;;) {
    int c = next();
    if (c < 0) break;
    if (c == ' ' || c == '\t' || c == '\n') continue;
    if ((c >= '0' && c <= '9') || c == '_') {
      int neg = c == '_', any = !neg, over = 0;
      uint64_t v = neg ? 0 : (uint64_t)(c - '0');
      while (peek() >= '0' && peek() <= '9') {
        int d = next() - '0';
        any = 1;
        if (v > (UINT64_MAX - 9) / 10) over = 1;
        else v = v * 10 + (uint64_t)d;
      }
      if (!any) {
        unknown('_');
        continue;
      }
      int64_t x;
      if (over || from_mag(v, neg, &x) != 0) {
        err("integer overflow");
        continue;
      }
      push(x);
      continue;
    }
    if (c != 0 && strchr("+-*/%^", c)) {
      if (depth < 2) {
        err("stack empty");
        continue;
      }
      int64_t a = stack[depth - 2], b = stack[depth - 1], r;
      if ((c == '/' || c == '%') && b == 0) {
        err("division by zero");
        continue;
      }
      if (c == '^' && b < 0) {
        err("negative exponent");
        continue;
      }
      if (binop(c, a, b, &r) != 0) {
        err("integer overflow");
        continue;
      }
      depth--;
      stack[depth - 1] = r;
      continue;
    }
    switch (c) {
    case 'v':
      if (!depth) err("stack empty");
      else if (stack[depth - 1] < 0) err("square root of negative number");
      else stack[depth - 1] = isqrt64(stack[depth - 1]);
      break;
    case 'p':
    case 'n':
    case 'd':
      if (!depth) {
        err("stack empty");
      } else if (c == 'p') {
        tb_out_i64(stack[depth - 1]);
        tb_out_byte('\n');
      } else if (c == 'n') {
        tb_out_i64(stack[--depth]);
      } else {
        push(stack[depth - 1]);
      }
      break;
    case 'f':
      for (size_t k = depth; k > 0; k--) {
        tb_out_i64(stack[k - 1]);
        tb_out_byte('\n');
      }
      break;
    case 'c': depth = 0; break;
    case 'r':
      if (depth < 2) {
        err("stack empty");
      } else {
        int64_t t = stack[depth - 1];
        stack[depth - 1] = stack[depth - 2];
        stack[depth - 2] = t;
      }
      break;
    case 'z': push((int64_t)depth); break;
    case 's':
    case 'l': {
      int r = next();
      if (r < 0) {
        unknown(c);
        goto done;
      }
      if (c == 'l') push(regs[r]);
      else if (!depth) err("stack empty");
      else regs[r] = stack[--depth];
      break;
    }
    case 'q': goto done;
    default: unknown(c); break;
    }
  }
done:
  tb_buf_free(&cur);
  free(stack);
  return had_error || file_failed ? 2 : 0;
}
