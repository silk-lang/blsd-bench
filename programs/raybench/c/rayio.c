#include "rb_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rb_fileio.h"
#include "rb_rayio.h"

static uint64_t get_le64(const unsigned char *p)
{
    uint64_t v = 0;
    int i;
    for (i = 7; i >= 0; i--)
        v = (v << 8) | (uint64_t)p[i];
    return v;
}

static void put_le64(unsigned char *p, uint64_t v)
{
    int i;
    for (i = 0; i < 8; i++)
        p[i] = (unsigned char)((v >> (8 * i)) & 0xffu);
}

int rays_read(const char *path, double **rays_out, size_t *n_out)
{
    unsigned char head[16], extra;
    unsigned char *buf = NULL;
    uint64_t n64;
    size_t n, bytes, got, k;
    double *rays;
    FILE *f = fopen(path, "rb");
    if (!f)
        return RB_RAYS_IO;
    got = fread(head, 1, sizeof head, f);
    if (got < sizeof head) {
        int e = ferror(f);
        fclose(f);
        return e ? RB_RAYS_IO : RB_RAYS_PARSE;
    }
    if (memcmp(head, "RBRAYS1\n", 8) != 0) {
        fclose(f);
        return RB_RAYS_PARSE;
    }
    n64 = get_le64(head + 8);
    if (n64 > RB_MAX_RAYS) {
        fclose(f);
        return RB_RAYS_PARSE;
    }
    n = (size_t)n64;
    bytes = n * 48u;
    buf = (unsigned char *)malloc(bytes ? bytes : 1u);
    if (!buf) {
        fclose(f);
        return RB_RAYS_NOMEM;
    }
    got = fread(buf, 1, bytes, f);
    if (got < bytes || fread(&extra, 1, 1, f) != 0) {
        int e = ferror(f);
        free(buf);
        fclose(f);
        return e ? RB_RAYS_IO : RB_RAYS_PARSE;
    }
    if (ferror(f)) {
        free(buf);
        fclose(f);
        return RB_RAYS_IO;
    }
    fclose(f);

    /* Decode in place: the buffer is malloc'd, so suitably aligned. */
    rays = (double *)(void *)buf;
    for (k = 0; k < n * 6u; k++) {
        uint64_t v = get_le64(buf + 8u * k);
        double x;
        if (((v >> 52) & 0x7ffu) == 0x7ffu) {
            free(buf);
            return RB_RAYS_PARSE; /* infinity or NaN */
        }
        memcpy(&x, &v, sizeof x);
        memcpy(buf + 8u * k, &x, sizeof x);
    }
    for (k = 0; k < n; k++) {
        const double *d = rays + 6u * k + 3u;
        if (d[0] == 0.0 && d[1] == 0.0 && d[2] == 0.0) {
            free(buf);
            return RB_RAYS_PARSE;
        }
    }
    *rays_out = rays;
    *n_out = n;
    return RB_RAYS_OK;
}

int hits_write(const char *path, const int64_t *ids, const double *ts, size_t n)
{
    size_t len = 16u + 16u * n, k;
    unsigned char *out = (unsigned char *)malloc(len);
    int rc;
    if (!out)
        return -1;
    memcpy(out, "RBHITS1\n", 8);
    put_le64(out + 8, (uint64_t)n);
    for (k = 0; k < n; k++) {
        unsigned char *p = out + 16u + 16u * k;
        uint64_t tb = 0;
        if (ids[k] >= 0)
            memcpy(&tb, &ts[k], sizeof tb);
        put_le64(p, (uint64_t)ids[k]);
        put_le64(p + 8, tb);
    }
    rc = rb_write_file(path, out, len);
    free(out);
    return rc;
}
