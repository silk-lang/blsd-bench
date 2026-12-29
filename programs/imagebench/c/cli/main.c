/* imgb command line (spec/m1.md section 2); dispatch happens outside the
 * pixel loops, once per run. */
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "imgb.h"

static const char HELP[] =
    "usage: imgb <command> <input>... --out PATH [options]\n"
    "commands:\n"
    "  gray IN           luma to R, G and B; keep alpha\n"
    "  composite BG OV   overlay OV on the opaque background BG\n"
    "  blur IN           5x5 binomial blur of every channel\n"
    "  histogram IN      256-bin luma histogram as text\n"
    "  resize IN         bilinear resize to --size WxH\n"
    "  transpose IN      swap rows and columns\n"
    "  pipeline IN       resize to --size WxH, blur, gray\n"
    "  copy IN           copy the pixels (control)\n"
    "options:\n"
    "  --out PATH        output file (required)\n"
    "  --size WxH        output size for resize and pipeline\n"
    "  --impl KIND       portable (default) or vector\n"
    "  --timings         print the processing time to stderr\n";

static const char *const COMMANDS[] = {"gray", "composite", "blur", "histogram", "resize", "transpose", "pipeline", "copy"};
static const int NINPUTS[] = {1, 2, 1, 1, 1, 1, 1, 1};
enum { C_GRAY, C_COMPOSITE, C_BLUR, C_HISTOGRAM, C_RESIZE, C_TRANSPOSE, C_PIPELINE, C_COPY, NCOMMANDS };

typedef struct Options {
    int cmd;
    const char *inputs[2];
    int ninputs;
    const char *out;
    uint32_t dw, dh;
    int has_size;
    int vector;
    int timings;
    int layout;      /* --test-layout given */
    uint32_t loff, lpad;
} Options;

/* [1-9][0-9]{0,4} */
static int dim_field(const char *s, size_t n, uint32_t *v) {
    if (n < 1 || n > 5 || s[0] < '1' || s[0] > '9') return 0;
    uint32_t r = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        r = r * 10u + (uint32_t)(s[i] - '0');
    }
    *v = r;
    return 1;
}

static int small_field(const char *s, size_t n, uint32_t max, uint32_t *v) {
    if (n < 1 || n > 2) return 0;
    uint32_t r = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        r = r * 10u + (uint32_t)(s[i] - '0');
    }
    if (r > max) return 0;
    *v = r;
    return 1;
}

static int parse_args(int argc, char **argv, Options *o) {
    memset(o, 0, sizeof *o);
    if (argc < 2) return fail_usage("missing command", NULL);
    const char *c = argv[1];
    if (!strcmp(c, "help") || !strcmp(c, "--help")) {
        fputs(HELP, stdout);
        return -1;
    }
    o->cmd = -1;
    for (int i = 0; i < NCOMMANDS; i++)
        if (!strcmp(c, COMMANDS[i])) o->cmd = i;
    if (o->cmd < 0) return fail_usage("unknown command ", c);
    int sized = o->cmd == C_RESIZE || o->cmd == C_PIPELINE;
    int seen[5] = {0, 0, 0, 0, 0};
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] == '-' && a[1] == '-') {
            int k = !strcmp(a, "--out") ? 0 : !strcmp(a, "--size") ? 1 : !strcmp(a, "--impl") ? 2
                  : !strcmp(a, "--timings") ? 3 : !strcmp(a, "--test-layout") ? 4 : -1;
            if (k < 0 || (k == 1 && !sized)) return fail_usage("unknown option ", a);
            if (seen[k]) return fail_usage("duplicate option ", a);
            seen[k] = 1;
            if (k == 3) {
                o->timings = 1;
                continue;
            }
            if (i + 1 >= argc) return fail_usage("missing value for ", a);
            const char *v = argv[++i];
            if (k == 0) {
                if (!v[0]) return fail_usage("bad value for --out", NULL);
                o->out = v;
            } else if (k == 2) {
                if (!strcmp(v, "portable")) o->vector = 0;
                else if (!strcmp(v, "vector")) o->vector = 1;
                else return fail_usage("bad value for --impl", NULL);
            } else if (k == 1) {
                const char *x = strchr(v, 'x');
                if (!x || !dim_field(v, (size_t)(x - v), &o->dw) || !dim_field(x + 1, strlen(x + 1), &o->dh))
                    return fail_usage("bad value for --size", NULL);
                if (o->dw > IMGB_MAX_DIM || o->dh > IMGB_MAX_DIM || (uint64_t)o->dw * o->dh > IMGB_MAX_AREA)
                    return fail_usage("value out of range for --size", NULL);
                o->has_size = 1;
            } else {
                const char *colon = strchr(v, ':');
                if (!colon || !small_field(v, (size_t)(colon - v), 31, &o->loff) ||
                    !small_field(colon + 1, strlen(colon + 1), 63, &o->lpad))
                    return fail_usage("bad value for --test-layout", NULL);
                o->layout = 1;
            }
            continue;
        }
        if (o->ninputs == NINPUTS[o->cmd]) return fail_usage("unexpected argument ", a);
        o->inputs[o->ninputs++] = a;
    }
    if (o->ninputs < NINPUTS[o->cmd]) return fail_usage("missing input", NULL);
    if (!o->out) return fail_usage("--out is required", NULL);
    if (sized && !o->has_size) return fail_usage("--size is required", NULL);
    return 0;
}

/* ---------------------------------------------------------------- buffers */

#define GUARD_IN 0x5Au
#define GUARD_OUT 0xA5u
#define GUARD_TAIL 64u

typedef struct Buf {
    uint8_t *base;
    size_t len;
    ImgView view;
    const char *name;
    uint8_t fill;
} Buf;

static Buf bufs[8];
static int nbufs;

/* A view with the run's layout: contiguous from a 64-byte boundary
 * normally; with --test-layout, the first pixel `off` bytes after it, `pad` extra bytes
 * per row and a 64-byte tail, every non-pixel byte set to the guard value. */
static int alloc_view(const Options *o, uint32_t w, uint32_t h, const char *name, uint8_t fill, ImgView *v) {
    size_t stride = (size_t)w * 4u + (o->layout ? o->lpad : 0);
    size_t off = o->layout ? o->loff : 0;
    size_t len = off + stride * h + (o->layout ? GUARD_TAIL : 0);
    uint8_t *p = NULL;
    if (posix_memalign((void **)&p, 64, len ? len : 1) != 0) return fail_memory();
    if (o->layout) memset(p, fill, len);
    v->data = p + off;
    v->width = w;
    v->height = h;
    v->stride = stride;
    if (o->layout) {
        Buf *b = &bufs[nbufs++];
        b->base = p;
        b->len = len;
        b->view = *v;
        b->name = name;
        b->fill = fill;
    }
    return 0;
}

static int check_guards(void) {
    for (int i = 0; i < nbufs; i++) {
        Buf *b = &bufs[i];
        size_t off = (size_t)(b->view.data - b->base), rowb = (size_t)b->view.width * 4u;
        for (size_t k = 0; k < b->len; k++) {
            int pixel = 0;
            if (k >= off && k < off + b->view.stride * b->view.height) pixel = (k - off) % b->view.stride < rowb;
            if (!pixel && b->base[k] != b->fill) {
                fprintf(stderr, "imgb: error: guard: %s byte %zu changed\n", b->name, k);
                return EXIT_GUARD;
            }
        }
    }
    return 0;
}

/* Copies v into a new contiguous buffer when it is not contiguous. */
static int contiguous(const ImgView *v, ImgView *out) {
    if (v->stride == (size_t)v->width * 4u) {
        *out = *v;
        return 0;
    }
    size_t rowb = (size_t)v->width * 4u;
    uint8_t *p = malloc(rowb * v->height ? rowb * v->height : 1);
    if (!p) return fail_memory();
    for (uint32_t y = 0; y < v->height; y++) memcpy(p + rowb * y, img_row(v, y), rowb);
    out->data = p;
    out->width = v->width;
    out->height = v->height;
    out->stride = rowb;
    return 0;
}

/* ---------------------------------------------------------------- main */

static void timings_line(const Options *o, const char *kernel, uint64_t pixels, uint64_t ns) {
    fprintf(stderr, "timings op=%s impl=%s kernel=%s pixels=%llu process_ns=%llu\n", COMMANDS[o->cmd],
            o->vector ? "vector" : "portable", kernel, (unsigned long long)pixels, (unsigned long long)ns);
}

static int run(int argc, char **argv) {
    Options o;
    int r = parse_args(argc, argv, &o);
    if (r == -1) return 0;
    if (r) return r;
    const char *op = COMMANDS[o.cmd];
    const char *kernel = "scalar";
    if (o.vector) {
        kernel = v_kernel_name(op);
        if (!kernel) {
            fprintf(stderr, "imgb: error: unsupported: --impl vector for %s\n", op);
            return EXIT_UNSUPPORTED;
        }
    }
    Image in[2];
    for (int i = 0; i < o.ninputs; i++)
        if ((r = pam_read(o.inputs[i], &in[i])) != 0) return r;
    ImgView src = in[0].view, src2 = {0};
    if (o.cmd == C_COMPOSITE) {
        ImgView b = in[0].view, f = in[1].view;
        if (b.width != f.width || b.height != f.height) {
            char msg[96];
            snprintf(msg, sizeof msg, "size %ux%u does not match background %ux%u", (unsigned)f.width,
                     (unsigned)f.height, (unsigned)b.width, (unsigned)b.height);
            return fail_input(o.inputs[1], msg);
        }
        for (uint32_t y = 0; y < b.height; y++)
            for (uint32_t x = 0; x < b.width; x++)
                if (img_row(&b, y)[4 * x + 3] != 255) {
                    char msg[64];
                    snprintf(msg, sizeof msg, "background not opaque at %u,%u", (unsigned)x, (unsigned)y);
                    return fail_input(o.inputs[0], msg);
                }
        src2 = f;
    }
    /* Inputs are copied into their own 64-byte aligned views (guarded with
     * --test-layout) before the timer (spec/m2.md). */
    {
        ImgView *vs[2] = {&src, &src2};
        const char *names[2] = {"input", "input2"};
        for (int i = 0; i < o.ninputs; i++) {
            ImgView nv;
            if ((r = alloc_view(&o, vs[i]->width, vs[i]->height, names[i], GUARD_IN, &nv)) != 0) return r;
            for (uint32_t y = 0; y < nv.height; y++) memcpy(img_row(&nv, y), img_row(vs[i], y), (size_t)nv.width * 4u);
            *vs[i] = nv;
        }
    }
    /* Allocate every output and temporary before the timer. */
    uint32_t ow = src.width, oh = src.height;
    if (o.cmd == C_RESIZE || o.cmd == C_PIPELINE) {
        ow = o.dw;
        oh = o.dh;
    } else if (o.cmd == C_TRANSPOSE) {
        ow = src.height;
        oh = src.width;
    }
    ImgView dst = {0}, a = {0}, b = {0};
    uint16_t *tmp = NULL;
    AxisTap *xt = NULL, *yt = NULL;
    uint32_t counts[256];
    if (o.cmd != C_HISTOGRAM && (r = alloc_view(&o, ow, oh, "output", GUARD_OUT, &dst)) != 0) return r;
    if (o.cmd == C_BLUR || o.cmd == C_PIPELINE) {
        size_t tl = (size_t)ow * oh * 4u * sizeof(uint16_t);
        if (posix_memalign((void **)&tmp, 64, tl ? tl : 1) != 0) return fail_memory();
    }
    if (o.cmd == C_RESIZE || o.cmd == C_PIPELINE) {
        xt = malloc(sizeof(AxisTap) * ow);
        yt = malloc(sizeof(AxisTap) * oh);
        if (!xt || !yt) return fail_memory();
    }
    if (o.cmd == C_PIPELINE) {
        if ((r = alloc_view(&o, ow, oh, "intermediate-a", GUARD_OUT, &a)) != 0) return r;
        if ((r = alloc_view(&o, ow, oh, "intermediate-b", GUARD_OUT, &b)) != 0) return r;
    }
    /* Pre-touch every buffer the passes write (spec/m2.md): faults stay outside the timer. */
    if (!o.layout) {
        if (o.cmd != C_HISTOGRAM) memset(dst.data, 0xA5, (size_t)ow * oh * 4u);
        if (a.data) memset(a.data, 0xA5, (size_t)ow * oh * 4u);
        if (b.data) memset(b.data, 0xA5, (size_t)ow * oh * 4u);
    }
    if (tmp) memset(tmp, 0xA5, (size_t)ow * oh * 4u * sizeof(uint16_t));
    if (xt) memset(xt, 0, sizeof(AxisTap) * ow);
    if (yt) memset(yt, 0, sizeof(AxisTap) * oh);
    memset(counts, 0xA5, sizeof counts);
    int vec = o.vector;
    uint64_t t0 = monotonic_ns();
    switch (o.cmd) {
    case C_GRAY: vec ? v_gray(&src, &dst) : k_gray(&src, &dst); break;
    case C_COMPOSITE: vec ? v_composite(&src, &src2, &dst) : k_composite(&src, &src2, &dst); break;
    case C_BLUR: vec ? v_blur(&src, tmp, &dst) : k_blur(&src, tmp, &dst); break;
    case C_HISTOGRAM: k_histogram(&src, counts); break;
    case C_COPY: k_copy(&src, &dst); break;
    case C_TRANSPOSE: k_transpose(&src, &dst); break;
    case C_RESIZE:
        k_resize_table(src.width, ow, xt);
        k_resize_table(src.height, oh, yt);
        k_resize(&src, xt, yt, &dst);
        break;
    case C_PIPELINE:
        k_resize_table(src.width, ow, xt);
        k_resize_table(src.height, oh, yt);
        k_resize(&src, xt, yt, &a);
        if (vec) {
            v_blur(&a, tmp, &b);
            v_gray(&b, &dst);
        } else {
            k_blur(&a, tmp, &b);
            k_gray(&b, &dst);
        }
        break;
    }
    uint64_t t1 = monotonic_ns();
    if (o.layout && (r = check_guards()) != 0) return r;
    uint64_t pixels = (uint64_t)ow * oh;
    if (o.cmd == C_HISTOGRAM) {
        static char text[256 * 24];
        size_t n = 0;
        for (int i = 0; i < 256; i++) n += (size_t)snprintf(text + n, sizeof text - n, "%d %u\n", i, (unsigned)counts[i]);
        if ((r = write_all(o.out, (const uint8_t *)text, n, NULL, 0)) != 0) return r;
    } else {
        ImgView w;
        if ((r = contiguous(&dst, &w)) != 0) return r;
        if ((r = pam_write(o.out, &w)) != 0) return r;
    }
    if (o.timings) timings_line(&o, kernel, pixels, t1 - t0);
    return 0;
}

int main(int argc, char **argv) {
    int r = run(argc, argv);
    if (fflush(stdout) != 0 && r == 0) r = EXIT_IO;
    return r;
}
