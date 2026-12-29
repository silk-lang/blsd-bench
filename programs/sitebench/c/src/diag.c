#include "sb_diag.h"
#include "sb_buf.h"

#include <stdlib.h>

const char *sb_err_name(sb_err e) {
    switch (e) {
    case SB_ERR_USAGE: return "usage";
    case SB_ERR_MISSING_INPUT: return "missing-input";
    case SB_ERR_BAD_UTF8: return "bad-utf8";
    case SB_ERR_FRONT_MATTER: return "front-matter";
    case SB_ERR_MISSING_TITLE: return "missing-title";
    case SB_ERR_BAD_VALUE: return "bad-value";
    case SB_ERR_TEMPLATE: return "template";
    case SB_ERR_IO: return "io";
    case SB_ERR_BAD_PATH: return "bad-path";
    case SB_ERR_CONFIG: return "config";
    case SB_ERR_TEMPLATE_CYCLE: return "template-cycle";
    case SB_ERR_UNCLOSED_FENCE: return "unclosed-fence";
    case SB_ERR_TOO_DEEP: return "too-deep";
    case SB_ERR_OUTPUT_COLLISION: return "output-collision";
    case SB_ERR_BROKEN_LINK: return "broken-link";
    case SB_ERR_BROKEN_ANCHOR: return "broken-anchor";
    case SB_ERR_NONE: break;
    }
    return "none";
}

int sb_diag_set(sb_diag *d, sb_err category, const char *path, size_t offset) {
    if (d->category == SB_ERR_NONE) {
        d->category = category;
        d->path = sb_xstrdup(path);
        d->offset = offset;
    }
    return -1;
}

void sb_diag_free(sb_diag *d) {
    free(d->path);
    d->path = NULL;
    d->category = SB_ERR_NONE;
    d->offset = 0;
}
