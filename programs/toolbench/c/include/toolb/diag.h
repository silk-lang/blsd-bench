#ifndef TOOLB_DIAG_H
#define TOOLB_DIAG_H
#include <stddef.h>

/* Diagnostics (spec/m1.md 1.4). Every line is "toolb: " + text + LF. */
void tb_diag_set_command(const char *name);
const char *tb_diag_command(void);
/* "toolb: " + text */
void tb_diag_plain(const char *text);
/* "toolb: CMD: " + text */
void tb_diag(const char *text);
/* "toolb: CMD: " + what + arg (arg is len bytes); returns 2. */
int tb_usage(const char *what, const char *arg);
int tb_usage_msg(const char *msg);
/* "toolb: CMD: OPERAND: REASON". */
void tb_file_error(const char *operand, const char *reason);
/* Fixed REASON text for an errno value. */
const char *tb_reason(int err);
/* realloc that reports "out of memory" and exits 2 on failure. */
void *tb_xrealloc(void *p, size_t n);

#endif
