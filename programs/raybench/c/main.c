/* rayb command line (spec m1.2 "Command line", spec m2.1 "Command line",
 * spec m3.1 "Changes to earlier milestones", spec m4.1 "--timings"). */
/* clock_gettime and CLOCK_MONOTONIC under -std=c11 (POSIX.1b); must come
 * before any system header, so it precedes rb_common.h here. */
#define _POSIX_C_SOURCE 199309L

#include "rb_common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "rb_bvh.h"
#include "rb_fileio.h"
#include "rb_hit.h"
#include "rb_ppm.h"
#include "rb_rayio.h"
#include "rb_render.h"
#include "rb_scene.h"

static void die(int code, const char *fmt, const char *a, const char *b)
{
    fputs("rayb: error: ", stderr);
    fprintf(stderr, fmt, a, b);
    fputc('\n', stderr);
    exit(code);
}

static void usage(const char *msg, const char *arg)
{
    die(RB_EXIT_USAGE, "usage: %s%s", msg, arg ? arg : "");
}

static void nomem(void)
{
    die(RB_EXIT_IO, "io: %s%s", "out of memory", "");
}

/* ASCII decimal digits only, at most 20 digits, lo..hi. */
static uint64_t parse_uint(const char *s, uint64_t lo, uint64_t hi, const char *opt)
{
    size_t n = strlen(s), i;
    uint64_t v = 0;
    int overflow = 0;
    if (n == 0 || n > 20)
        usage("bad value for ", opt);
    for (i = 0; i < n; i++) {
        unsigned d;
        if (s[i] < '0' || s[i] > '9')
            usage("bad value for ", opt);
        d = (unsigned)(s[i] - '0');
        if (v > (UINT64_MAX - d) / 10u)
            overflow = 1;
        else
            v = v * 10u + d;
    }
    if (overflow || v < lo || v > hi)
        usage("value out of range for ", opt);
    return v;
}

enum { K_STR, K_UINT, K_FLAG, K_MODE };

typedef struct {
    const char *name;
    int kind;
    uint64_t lo, hi;
    int seen;
    const char *str;
    uint64_t val;
} Opt;

/* Positional paths first (none may start with "--"), then options in any
 * order, each at most once; --out is required. */
static void parse_args(int argc, char **argv, int npos, const char *cmd, Opt *opts, int nopts)
{
    int i, o;
    for (i = 0; i < npos; i++)
        if (i >= argc || strncmp(argv[i], "--", 2) == 0) {
            fprintf(stderr, "rayb: error: usage: %s needs %d path argument(s)\n", cmd, npos);
            exit(RB_EXIT_USAGE);
        }
    i = npos;
    while (i < argc) {
        const char *k = argv[i];
        int found = -1;
        for (o = 0; o < nopts; o++)
            if (strcmp(k, opts[o].name) == 0)
                found = o;
        if (found < 0)
            usage("unknown option ", k);
        if (opts[found].seen)
            usage("duplicate option ", k);
        opts[found].seen = 1;
        if (opts[found].kind == K_FLAG) {
            opts[found].val = 1;
            i++;
            continue;
        }
        if (i + 1 >= argc)
            usage("missing value for ", k);
        opts[found].str = argv[i + 1];
        if (opts[found].kind == K_UINT)
            opts[found].val = parse_uint(argv[i + 1], opts[found].lo, opts[found].hi, k);
        else if (opts[found].kind == K_MODE) {
            if (strcmp(argv[i + 1], "bvh") == 0)
                opts[found].val = 0;
            else if (strcmp(argv[i + 1], "brute") == 0)
                opts[found].val = 1;
            else
                usage("bad value for ", k);
        }
        i += 2;
    }
    if (!opts[0].seen) /* --out is always opts[0] */
        usage("--out is required", NULL);
}

static void load_scene(const char *path, Scene *sc)
{
    size_t len = 0;
    unsigned char *data = rb_read_file(path, &len);
    ParseError perr;
    int rc;
    if (!data)
        die(RB_EXIT_IO, "io: %s: %s", path, "cannot read");
    rc = scene_parse(data, len, path, sc, &perr);
    free(data);
    if (rc == RB_SCENE_NOMEM)
        die(RB_EXIT_IO, "io: %s: %s", path, "out of memory");
    if (rc == RB_SCENE_IO)
        die(RB_EXIT_IO, "io: %s: %s", perr.path, "cannot read");
    if (rc != RB_SCENE_OK) {
        fprintf(stderr, "rayb: error: parse: %s:%ld: %s\n", perr.path ? perr.path : path,
                perr.line, perr.msg);
        exit(RB_EXIT_PARSE);
    }
    parse_error_free(&perr);
}

/* --timings (spec m4.1): stage times in milliseconds from a monotonic clock,
 * printed as one stderr line after the output is written. */
enum { TM_PARSE, TM_BUILD, TM_WORK, TM_WRITE, TM_COUNT };

typedef struct {
    double last;
    double ms[TM_COUNT];
} Timings;

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

static void timings_start(Timings *tm)
{
    int k;
    for (k = 0; k < TM_COUNT; k++)
        tm->ms[k] = 0.0;
    tm->last = now_ms();
}

/* Adds the time since the previous lap to `stage`. */
static void timings_lap(Timings *tm, int stage)
{
    double t = now_ms();
    tm->ms[stage] += t - tm->last;
    tm->last = t;
}

static void timings_print(const Timings *tm)
{
    fprintf(stderr, "timings parse_ms=%.3f build_ms=%.3f work_ms=%.3f write_ms=%.3f\n",
            tm->ms[TM_PARSE], tm->ms[TM_BUILD], tm->ms[TM_WORK], tm->ms[TM_WRITE]);
}

static void print_trace_stats(const char *prefix, uint64_t rays, const TraceCounters *c)
{
    fprintf(stderr, "stats rays=%llu%s nodes=%llu boxes=%llu prims=%llu\n",
            (unsigned long long)rays, prefix, (unsigned long long)c->nodes,
            (unsigned long long)c->boxes, (unsigned long long)c->prims);
}

enum { R_OUT, R_WORKERS, R_SPP, R_DEPTH, R_SEED, R_STATS, R_TIMINGS, R_COUNT };

static int cmd_render(int argc, char **argv)
{
    Opt opts[R_COUNT] = {
        {"--out", K_STR, 0, 0, 0, NULL, 0},
        {"--workers", K_UINT, 1, 64, 0, NULL, 1},
        {"--spp", K_UINT, 1, 1024, 0, NULL, 1},
        {"--depth", K_UINT, 0, 16, 0, NULL, 0},
        {"--seed", K_UINT, 0, UINT64_MAX, 0, NULL, 1},
        {"--stats", K_FLAG, 0, 0, 0, NULL, 0},
        {"--timings", K_FLAG, 0, 0, 0, NULL, 0},
    };
    unsigned char *rgb;
    Scene sc;
    Bvh bvh;
    Tracer tr;
    RenderStats st;
    RenderOptions ro;
    Timings tm;
    int w;

    timings_start(&tm);
    parse_args(argc, argv, 1, "render", opts, R_COUNT);
    load_scene(argv[0], &sc);
    timings_lap(&tm, TM_PARSE);

    ro.spp = (int)opts[R_SPP].val;
    ro.depth = (int)opts[R_DEPTH].val;
    ro.workers = (int)opts[R_WORKERS].val;
    ro.seed = opts[R_SEED].val;
    if (bvh_build(&sc, &bvh) != 0 || tracer_init(&tr, &sc, &bvh) != 0)
        nomem();
    timings_lap(&tm, TM_BUILD);
    rgb = (unsigned char *)malloc((size_t)sc.width * (size_t)sc.height * 3u);
    if (!rgb || render_image(&sc, &tr, &ro, rgb, &st) != 0)
        nomem();
    timings_lap(&tm, TM_WORK);
    if (ppm_write(opts[R_OUT].str, sc.width, sc.height, rgb) != 0)
        die(RB_EXIT_IO, "io: %s: %s", opts[R_OUT].str, "cannot write");
    timings_lap(&tm, TM_WRITE);
    if (opts[R_STATS].seen) {
        fprintf(stderr,
                "stats rays=%llu shadow=%llu secondary=%llu nodes=%llu boxes=%llu prims=%llu\n",
                (unsigned long long)st.primary, (unsigned long long)st.shadow,
                (unsigned long long)st.secondary, (unsigned long long)st.ctr.nodes,
                (unsigned long long)st.ctr.boxes, (unsigned long long)st.ctr.prims);
        fprintf(stderr, "workers %d tiles", st.workers);
        for (w = 0; w < st.workers; w++)
            fprintf(stderr, " %llu", (unsigned long long)st.tiles[w]);
        fputc('\n', stderr);
    }
    if (opts[R_TIMINGS].seen)
        timings_print(&tm);
    free(rgb);
    tracer_free(&tr);
    bvh_free(&bvh);
    scene_free(&sc);
    return RB_EXIT_OK;
}

enum { B_OUT, B_STATS, B_TIMINGS, B_COUNT };

static int cmd_build(int argc, char **argv)
{
    Opt opts[B_COUNT] = {
        {"--out", K_STR, 0, 0, 0, NULL, 0},
        {"--stats", K_FLAG, 0, 0, 0, NULL, 0},
        {"--timings", K_FLAG, 0, 0, 0, NULL, 0},
    };
    Scene sc;
    Bvh bvh;
    Timings tm;
    char text[512];
    int len;

    timings_start(&tm);
    parse_args(argc, argv, 1, "build", opts, B_COUNT);
    load_scene(argv[0], &sc);
    timings_lap(&tm, TM_PARSE);
    if (bvh_build(&sc, &bvh) != 0)
        nomem();
    timings_lap(&tm, TM_BUILD);
    len = snprintf(text, sizeof text,
                   "raybench-bvh 1\nprimitives %llu\nnodes %llu\nleaves %llu\ndepth %u\n"
                   "digest %016llx\n",
                   (unsigned long long)sc.nprims, (unsigned long long)bvh.nnodes,
                   (unsigned long long)bvh.leaves, bvh.depth,
                   (unsigned long long)bvh_digest(&bvh));
    if (rb_write_file(opts[B_OUT].str, (const unsigned char *)text, (size_t)len) != 0)
        die(RB_EXIT_IO, "io: %s: %s", opts[B_OUT].str, "cannot write");
    timings_lap(&tm, TM_WRITE);
    if (opts[B_STATS].seen)
        fprintf(stderr, "stats primitives=%llu nodes=%llu\n", (unsigned long long)sc.nprims,
                (unsigned long long)bvh.nnodes);
    if (opts[B_TIMINGS].seen)
        timings_print(&tm);
    bvh_free(&bvh);
    scene_free(&sc);
    return RB_EXIT_OK;
}

enum { T_OUT, T_MODE, T_STATS, T_TIMINGS, T_COUNT };

static int cmd_trace(int argc, char **argv)
{
    Opt opts[T_COUNT] = {
        {"--out", K_STR, 0, 0, 0, NULL, 0},
        {"--mode", K_MODE, 0, 0, 0, NULL, 0},
        {"--stats", K_FLAG, 0, 0, 0, NULL, 0},
        {"--timings", K_FLAG, 0, 0, 0, NULL, 0},
    };
    Scene sc;
    Bvh bvh;
    Tracer tr;
    Timings tm;
    TraceCounters ctr = {0, 0, 0};
    TraceStackEnt *stack = NULL;
    double *rays = NULL, *ts;
    int64_t *ids;
    size_t n = 0, k;
    uint64_t nhits = 0;
    int brute, rc;

    timings_start(&tm);
    parse_args(argc, argv, 2, "trace", opts, T_COUNT);
    brute = opts[T_MODE].val == 1;
    load_scene(argv[0], &sc);
    rc = rays_read(argv[1], &rays, &n);
    if (rc == RB_RAYS_IO)
        die(RB_EXIT_IO, "io: %s: %s", argv[1], "cannot read");
    if (rc == RB_RAYS_PARSE) {
        fprintf(stderr, "rayb: error: parse: %s:0: bad ray stream\n", argv[1]);
        exit(RB_EXIT_PARSE);
    }
    if (rc != RB_RAYS_OK)
        nomem();
    timings_lap(&tm, TM_PARSE);

    memset(&bvh, 0, sizeof bvh);
    if (!brute && bvh_build(&sc, &bvh) != 0)
        nomem();
    if (tracer_init(&tr, &sc, brute ? NULL : &bvh) != 0)
        nomem();
    timings_lap(&tm, TM_BUILD);
    ids = (int64_t *)malloc((n ? n : 1u) * sizeof *ids);
    ts = (double *)malloc((n ? n : 1u) * sizeof *ts);
    stack = (TraceStackEnt *)malloc(tr.stack_cap * sizeof *stack);
    if (!ids || !ts || !stack)
        nomem();
    for (k = 0; k < n; k++) {
        const double *r = rays + 6u * k;
        if (brute)
            ids[k] = trace_brute(&tr, r, r + 3, &ctr, &ts[k]);
        else
            ids[k] = trace_bvh(&tr, stack, r, r + 3, RB_TMAX, &ctr, &ts[k]);
        if (ids[k] >= 0)
            nhits++;
    }
    timings_lap(&tm, TM_WORK);
    if (hits_write(opts[T_OUT].str, ids, ts, n) != 0)
        die(RB_EXIT_IO, "io: %s: %s", opts[T_OUT].str, "cannot write");
    timings_lap(&tm, TM_WRITE);
    if (opts[T_STATS].seen) {
        char hb[40];
        snprintf(hb, sizeof hb, " hits=%llu", (unsigned long long)nhits);
        print_trace_stats(hb, (uint64_t)n, &ctr);
    }
    if (opts[T_TIMINGS].seen)
        timings_print(&tm);
    free(ids);
    free(ts);
    free(stack);
    free(rays);
    tracer_free(&tr);
    bvh_free(&bvh);
    scene_free(&sc);
    return RB_EXIT_OK;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        usage("rayb render|build|trace ...", NULL);
    if (strcmp(argv[1], "render") == 0)
        return cmd_render(argc - 2, argv + 2);
    if (strcmp(argv[1], "build") == 0)
        return cmd_build(argc - 2, argv + 2);
    if (strcmp(argv[1], "trace") == 0)
        return cmd_trace(argc - 2, argv + 2);
    usage("unknown command ", argv[1]);
    return RB_EXIT_USAGE;
}
