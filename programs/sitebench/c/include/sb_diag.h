/* Diagnostics: `error CATEGORY PATH OFFSET`. */
#ifndef SB_DIAG_H
#define SB_DIAG_H

#include <stddef.h>

/* Stable diagnostic categories (m1 section 5, m2 section 10), plus `io` for OS failures. */
typedef enum {
    SB_ERR_NONE = 0,
    SB_ERR_USAGE,
    SB_ERR_MISSING_INPUT,
    SB_ERR_BAD_UTF8,
    SB_ERR_FRONT_MATTER,
    SB_ERR_MISSING_TITLE,
    SB_ERR_BAD_VALUE,
    SB_ERR_TEMPLATE,
    SB_ERR_IO,
    SB_ERR_BAD_PATH,
    SB_ERR_CONFIG,
    SB_ERR_TEMPLATE_CYCLE,
    SB_ERR_UNCLOSED_FENCE,
    SB_ERR_TOO_DEEP,
    SB_ERR_OUTPUT_COLLISION,
    SB_ERR_BROKEN_LINK,
    SB_ERR_BROKEN_ANCHOR
} sb_err;

typedef struct {
    sb_err category;
    char *path;    /* owned; relative to SRC, or as given for OUT/CACHE/stats */
    size_t offset; /* zero-based byte offset into the original file */
} sb_diag;

const char *sb_err_name(sb_err e);
/* Record an error (first one wins); returns -1 for convenient `return`. */
int sb_diag_set(sb_diag *d, sb_err category, const char *path, size_t offset);
void sb_diag_free(sb_diag *d);

#endif
