/* Shared line and token rules of scene and OBJ files (spec m1.2 "Scene
 * file", spec m2.1 "OBJ subset"). */
#ifndef RB_LEX_H
#define RB_LEX_H

#include "rb_common.h"

#define RB_MAX_LINE 4096
#define RB_MAX_FILE (64L * 1024L * 1024L)
#define RB_MAX_COORD 1000000.0
/* A line holds at most 4096 bytes, so at most 2048 tokens. */
#define RB_MAX_TOKENS (RB_MAX_LINE / 2 + 1)

typedef struct {
    const unsigned char *p;
    size_t n;
} Tok;

typedef struct {
    const unsigned char *data;
    size_t len, pos;
    long no; /* number of the line last returned */
} LineIter;

void lex_init(LineIter *it, const unsigned char *data, size_t len);

/* Advances to the next directive line (comments and blank lines skipped) and
 * splits it into toks. Returns 1 with *nt >= 1 tokens, 0 at the end of the
 * data, -1 on a line error (it->no is the line, *msg the reason). */
int lex_next(LineIter *it, Tok *toks, int *nt, const char **msg);

int tok_eq(Tok t, const char *s);

/* Number: -?[0-9]+(\.[0-9]+)?, at most 15 digits, at most 9 after the point,
 * value double(m) / double(10^k), |v| <= 1e6. Returns 1 on success. */
int lex_number(Tok t, double *out);

/* Integer: -?[0-9]{1,10}, then lo..hi. Returns 1 on success. */
int lex_int(Tok t, long lo, long hi, long *out);

#endif
