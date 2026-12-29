#ifndef TOOLB_OPTS_H
#define TOOLB_OPTS_H

/* POSIX-style option scanning (spec/m1.md 1.5). argv[0] is the command
 * name. spec lists letters; a letter followed by ':' takes an argument. */
typedef struct {
  int argc;
  char **argv;
  int index;      /* next argument to look at; first operand at the end */
  int pos;        /* position inside the current cluster, 0 if none */
  const char *arg;
} tb_opts;

void tb_opts_init(tb_opts *o, int argc, char **argv);
/* Next option letter; -1 when options end (o->index is the first operand);
 * '?' after printing a usage diagnostic (the caller exits with 2). */
int tb_opts_next(tb_opts *o, const char *spec);

#endif
