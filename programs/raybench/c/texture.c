#include "rb_common.h"

#include <math.h>

#include "rb_texture.h"

/* [1-9][0-9]{0,3} at *pos; returns the value or -1. */
static int header_dim(const unsigned char *b, size_t len, size_t *pos)
{
    size_t i = *pos;
    int v = 0, nd = 0;
    if (i >= len || b[i] < '1' || b[i] > '9')
        return -1;
    while (i < len && b[i] >= '0' && b[i] <= '9' && nd < 4) {
        v = v * 10 + (b[i] - '0');
        i++;
        nd++;
    }
    *pos = i;
    return v;
}

const char *texture_parse(unsigned char *buf, size_t len, Texture *tex)
{
    size_t pos = 3, need;
    int w, h;
    if (len < 3 || buf[0] != 'P' || buf[1] != '6' || buf[2] != '\n')
        return "bad texture header";
    w = header_dim(buf, len, &pos);
    if (w < 0 || pos >= len || buf[pos] != ' ')
        return "bad texture header";
    pos++;
    h = header_dim(buf, len, &pos);
    if (h < 0 || pos >= len || buf[pos] != '\n')
        return "bad texture header";
    pos++;
    if (len - pos < 4 || buf[pos] != '2' || buf[pos + 1] != '5' || buf[pos + 2] != '5' ||
        buf[pos + 3] != '\n')
        return "bad texture header";
    pos += 4;
    if (w > 4096 || h > 4096)
        return "bad texture size";
    need = (size_t)w * (size_t)h * 3u;
    if (len - pos != need)
        return "bad texture size";
    tex->w = w;
    tex->h = h;
    tex->buf = buf;
    tex->data = buf + pos;
    return NULL;
}

void texture_lookup(const Texture *tex, double s, double t, double out[3])
{
    double fs = s - floor(s);
    double ft = t - floor(t);
    double xs = fs * (double)tex->w;
    double ys = ft * (double)tex->h;
    long x, y;
    const unsigned char *px;
    /* int() truncates toward zero; fs, ft are in [0, 1] (NaN cannot occur
     * for finite hit points). */
    x = (long)xs;
    if (x >= tex->w)
        x = tex->w - 1;
    y = (long)ys;
    if (y >= tex->h)
        y = tex->h - 1;
    px = tex->data + ((size_t)(tex->h - 1 - y) * (size_t)tex->w + (size_t)x) * 3u;
    out[0] = px[0] / 255.0;
    out[1] = px[1] / 255.0;
    out[2] = px[2] / 255.0;
}
