#include "rb_common.h"

#include <string.h>

#include "rb_lex.h"

static int is_digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

int tok_eq(Tok t, const char *s)
{
    size_t n = strlen(s);
    return t.n == n && memcmp(t.p, s, n) == 0;
}

int lex_number(Tok t, double *out)
{
    static const double pow10[10] = {1.0, 10.0, 100.0, 1000.0, 10000.0, 100000.0,
                                     1000000.0, 10000000.0, 100000000.0, 1000000000.0};
    size_t i = 0, ip = 0, fp = 0;
    int neg = 0;
    uint64_t m = 0;
    double v;
    if (i < t.n && t.p[i] == '-') {
        neg = 1;
        i++;
    }
    while (i < t.n && is_digit(t.p[i])) {
        if (ip + fp < 15)
            m = m * 10u + (uint64_t)(t.p[i] - '0');
        ip++;
        i++;
    }
    if (ip == 0)
        return 0;
    if (i < t.n && t.p[i] == '.') {
        i++;
        while (i < t.n && is_digit(t.p[i])) {
            if (ip + fp < 15)
                m = m * 10u + (uint64_t)(t.p[i] - '0');
            fp++;
            i++;
        }
        if (fp == 0)
            return 0;
    }
    if (i != t.n)
        return 0;
    if (ip + fp > 15 || fp > 9)
        return 0;
    v = (double)m / pow10[fp];
    if (neg)
        v = -v;
    if (v > RB_MAX_COORD || v < -RB_MAX_COORD)
        return 0;
    *out = v;
    return 1;
}

int lex_int(Tok t, long lo, long hi, long *out)
{
    size_t i = 0, nd = 0;
    int neg = 0;
    long long v = 0;
    if (i < t.n && t.p[i] == '-') {
        neg = 1;
        i++;
    }
    while (i < t.n && is_digit(t.p[i])) {
        v = v * 10 + (t.p[i] - '0');
        nd++;
        i++;
        if (nd > 10)
            return 0;
    }
    if (nd == 0 || i != t.n)
        return 0;
    if (neg)
        v = -v;
    if (v < lo || v > hi)
        return 0;
    *out = (long)v;
    return 1;
}

void lex_init(LineIter *it, const unsigned char *data, size_t len)
{
    it->data = data;
    it->len = len;
    it->pos = 0;
    it->no = 0;
}

int lex_next(LineIter *it, Tok *toks, int *nt, const char **msg)
{
    while (it->pos < it->len) {
        const unsigned char *line = it->data + it->pos;
        const unsigned char *nl = (const unsigned char *)memchr(line, '\n', it->len - it->pos);
        size_t n = nl ? (size_t)(nl - line) : it->len - it->pos;
        size_t i;
        int k;
        it->pos += n + (nl ? 1u : 0u);
        it->no++;

        if (n > RB_MAX_LINE) {
            *msg = "line too long";
            return -1;
        }
        if (memchr(line, '\r', n)) {
            *msg = "carriage return";
            return -1;
        }
        for (i = 0; i < n && (line[i] == ' ' || line[i] == '\t'); i++)
            ;
        if (i == n || line[i] == '#')
            continue;
        for (i = 0; i < n; i++) {
            unsigned char c = line[i];
            if (c >= 0x80 || (c < 0x20 && c != 0x09) || c == 0x7F) {
                *msg = "invalid byte";
                return -1;
            }
        }
        k = 0;
        i = 0;
        while (i < n) {
            size_t s;
            while (i < n && (line[i] == ' ' || line[i] == '\t'))
                i++;
            if (i >= n)
                break;
            s = i;
            while (i < n && line[i] != ' ' && line[i] != '\t')
                i++;
            toks[k].p = line + s;
            toks[k].n = i - s;
            k++;
        }
        *nt = k;
        return 1;
    }
    return 0;
}
