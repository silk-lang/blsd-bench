/* PAM subset reader and writer (spec/m1.md section 1), diagnostics, clock. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "imgb.h"

int fail_usage(const char *msg, const char *arg) {
    fprintf(stderr, "imgb: error: usage: %s%s\n", msg, arg ? arg : "");
    return EXIT_USAGE;
}

int fail_input(const char *path, const char *msg) {
    fprintf(stderr, "imgb: error: input: %s: %s\n", path, msg);
    return EXIT_INPUT;
}

int fail_io(const char *path, const char *what) {
    fprintf(stderr, "imgb: error: io: %s: %s\n", path, what);
    return EXIT_IO;
}

int fail_memory(void) {
    fputs("imgb: error: memory: out of memory\n", stderr);
    return EXIT_IO;
}

uint64_t monotonic_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

/* Reads the whole file. Returns 0, or -1 (cannot read), -2 (out of memory). */
static int read_file(const char *path, uint8_t **data, size_t *len) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    size_t cap = 4096;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) cap = (size_t)st.st_size + 1;
    uint8_t *buf = malloc(cap);
    if (!buf) {
        close(fd);
        return -2;
    }
    size_t n = 0;
    for (;;) {
        if (n == cap) {
            size_t ncap = cap * 2;
            uint8_t *nb = realloc(buf, ncap);
            if (!nb) {
                free(buf);
                close(fd);
                return -2;
            }
            buf = nb;
            cap = ncap;
        }
        ssize_t r = read(fd, buf + n, cap - n);
        if (r < 0) {
            if (errno == EINTR) continue;
            free(buf);
            close(fd);
            return -1;
        }
        if (r == 0) break;
        n += (size_t)r;
    }
    close(fd);
    *data = buf;
    *len = n;
    return 0;
}

static int match(const uint8_t *d, size_t len, size_t *pos, const char *lit) {
    size_t n = strlen(lit);
    if (len - *pos < n || memcmp(d + *pos, lit, n) != 0) return 0;
    *pos += n;
    return 1;
}

/* Value field: "0" or 1..9 digits without a leading zero, then LF. */
static int value(const uint8_t *d, size_t len, size_t *pos, uint32_t *out) {
    size_t p = *pos, start = p;
    uint32_t v = 0;
    while (p < len && d[p] >= '0' && d[p] <= '9') {
        if (p - start >= 9) return 0;
        v = v * 10u + (uint32_t)(d[p] - '0');
        p++;
    }
    size_t nd = p - start;
    if (nd == 0 || p >= len || d[p] != '\n') return 0;
    if (nd > 1 && d[start] == '0') return 0;
    *out = v;
    *pos = p + 1;
    return 1;
}

/* Returns NULL if valid, else the spec message. */
static const char *parse(const uint8_t *d, size_t len, uint32_t *w, uint32_t *h, size_t *off) {
    size_t pos = 0;
    if (!match(d, len, &pos, "P7\n")) return "not a PAM file";
    if (!match(d, len, &pos, "WIDTH ") || !value(d, len, &pos, w)) return "unsupported header";
    if (!match(d, len, &pos, "HEIGHT ") || !value(d, len, &pos, h)) return "unsupported header";
    if (!match(d, len, &pos, "DEPTH 4\n") || !match(d, len, &pos, "MAXVAL 255\n") ||
        !match(d, len, &pos, "TUPLTYPE RGB_ALPHA\n") || !match(d, len, &pos, "ENDHDR\n"))
        return "unsupported header";
    if (*w == 0 || *w > IMGB_MAX_DIM || *h == 0 || *h > IMGB_MAX_DIM) return "dimension out of range";
    if ((uint64_t)*w * (uint64_t)*h > IMGB_MAX_AREA) return "image too large";
    uint64_t n = (uint64_t)*w * (uint64_t)*h * 4u;
    uint64_t r = (uint64_t)(len - pos);
    if (r < n) return "truncated pixel data";
    if (r > n) return "trailing data";
    *off = pos;
    return NULL;
}

int pam_read(const char *path, Image *out) {
    uint8_t *data = NULL;
    size_t len = 0;
    int r = read_file(path, &data, &len);
    if (r == -1) return fail_io(path, "cannot read");
    if (r == -2) return fail_memory();
    uint32_t w = 0, h = 0;
    size_t off = 0;
    const char *msg = parse(data, len, &w, &h, &off);
    if (msg) {
        free(data);
        return fail_input(path, msg);
    }
    out->file = data;
    out->file_len = len;
    out->view.data = data + off;
    out->view.width = w;
    out->view.height = h;
    out->view.stride = (size_t)w * 4u;
    return 0;
}

int write_all(const char *path, const uint8_t *a, size_t alen, const uint8_t *b, size_t blen) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return fail_io(path, "cannot write");
    const uint8_t *parts[2] = {a, b};
    size_t lens[2] = {alen, blen};
    for (int i = 0; i < 2; i++) {
        size_t off = 0;
        while (off < lens[i]) {
            ssize_t n = write(fd, parts[i] + off, lens[i] - off);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                close(fd);
                return fail_io(path, "cannot write");
            }
            off += (size_t)n;
        }
    }
    if (close(fd) != 0) return fail_io(path, "cannot write");
    return 0;
}

/* The view must be contiguous (stride == width * 4). */
int pam_write(const char *path, const ImgView *v) {
    char hdr[128];
    int n = snprintf(hdr, sizeof hdr, "P7\nWIDTH %u\nHEIGHT %u\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n",
                     (unsigned)v->width, (unsigned)v->height);
    return write_all(path, (const uint8_t *)hdr, (size_t)n, v->data, (size_t)v->width * v->height * 4u);
}
