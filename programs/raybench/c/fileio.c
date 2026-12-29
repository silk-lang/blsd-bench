#include "rb_common.h"

#include <stdio.h>
#include <stdlib.h>

#include "rb_fileio.h"
#include "rb_lex.h"

unsigned char *rb_read_file(const char *path, size_t *len_out)
{
    size_t cap = (size_t)1 << 16, len = 0, limit = (size_t)RB_MAX_FILE + 1u;
    unsigned char *buf;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    buf = (unsigned char *)malloc(cap);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    for (;;) {
        size_t want, got;
        if (len == cap) {
            unsigned char *nb;
            cap *= 2u;
            nb = (unsigned char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                fclose(f);
                return NULL;
            }
            buf = nb;
        }
        want = cap - len;
        if (want > limit - len)
            want = limit - len;
        got = fread(buf + len, 1, want, f);
        len += got;
        if (got < want) {
            if (ferror(f)) {
                free(buf);
                fclose(f);
                return NULL;
            }
            break;
        }
        if (len >= limit)
            break;
    }
    fclose(f);
    *len_out = len;
    return buf;
}

int rb_write_file(const char *path, const unsigned char *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    int ok = 1;
    if (!f)
        return -1;
    if (len > 0)
        ok = fwrite(data, 1, len, f) == len;
    if (fclose(f) != 0)
        ok = 0;
    if (!ok)
        remove(path);
    return ok ? 0 : -1;
}
