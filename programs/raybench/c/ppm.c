#include "rb_common.h"

#include <stdio.h>

#include "rb_ppm.h"

int ppm_write(const char *path, int width, int height, const unsigned char *rgb)
{
    size_t n = (size_t)width * (size_t)height * 3u;
    FILE *f = fopen(path, "wb");
    int ok;
    if (!f)
        return -1;
    ok = fprintf(f, "P6\n%d %d\n255\n", width, height) > 0;
    if (ok && n > 0)
        ok = fwrite(rgb, 1, n, f) == n;
    if (fclose(f) != 0)
        ok = 0;
    if (!ok)
        remove(path);
    return ok ? 0 : -1;
}
