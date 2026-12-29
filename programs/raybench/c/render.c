#include "rb_common.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#include "rb_camera.h"
#include "rb_render.h"
#include "rb_sampling.h"
#include "rb_shade.h"

typedef struct {
    const Scene *sc;
    const Camera *cam;
    const RenderOptions *opt;
    unsigned char *rgb;
    int tiles_x;
    unsigned ntiles;
    atomic_uint next; /* the shared next-tile counter */
} Job;

typedef struct {
    Job *job;
    ShadeCtx ctx;
    uint64_t tiles;
} Worker;

static unsigned char quantize(double x)
{
    double y = x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x);
    return (unsigned char)floor(255.0 * y + 0.5);
}

static void render_pixel(Worker *wk, int i, int j)
{
    const Job *job = wk->job;
    const Scene *sc = job->sc;
    int spp = job->opt->spp, s;
    uint64_t pix = (uint64_t)j * (uint64_t)sc->width + (uint64_t)i;
    double acc[3] = {0.0, 0.0, 0.0}, n;
    unsigned char *px = job->rgb + pix * 3u;
    for (s = 0; s < spp; s++) {
        double sx, sy, o[3], d[3], c[3];
        Ray ray;
        if (spp == 1) {
            sx = 0.5;
            sy = 0.5;
        } else {
            sx = rb_rand01(job->opt->seed, pix, (uint64_t)s, 0);
            sy = rb_rand01(job->opt->seed, pix, (uint64_t)s, 1);
        }
        ray = camera_ray(job->cam, i, j, sx, sy);
        o[0] = ray.o.x;
        o[1] = ray.o.y;
        o[2] = ray.o.z;
        d[0] = ray.d.x;
        d[1] = ray.d.y;
        d[2] = ray.d.z;
        wk->ctx.primary++;
        rb_trace(&wk->ctx, o, d, job->opt->depth, c);
        acc[0] = acc[0] + c[0];
        acc[1] = acc[1] + c[1];
        acc[2] = acc[2] + c[2];
    }
    n = (double)spp;
    px[0] = quantize(acc[0] / n);
    px[1] = quantize(acc[1] / n);
    px[2] = quantize(acc[2] / n);
}

static void *worker_main(void *arg)
{
    Worker *wk = (Worker *)arg;
    Job *job = wk->job;
    const Scene *sc = job->sc;
    for (;;) {
        unsigned t = atomic_fetch_add_explicit(&job->next, 1u, memory_order_relaxed);
        int tx, ty, i, j, i1, j1;
        if (t >= job->ntiles)
            break;
        tx = (int)(t % (unsigned)job->tiles_x) * RB_TILE;
        ty = (int)(t / (unsigned)job->tiles_x) * RB_TILE;
        i1 = tx + RB_TILE < sc->width ? tx + RB_TILE : sc->width;
        j1 = ty + RB_TILE < sc->height ? ty + RB_TILE : sc->height;
        for (j = ty; j < j1; j++)
            for (i = tx; i < i1; i++)
                render_pixel(wk, i, j);
        wk->tiles++;
    }
    return NULL;
}

int render_image(const Scene *sc, const Tracer *tr, const RenderOptions *opt, unsigned char *rgb,
                 RenderStats *st)
{
    Camera cam;
    Job job;
    Worker *wks;
    pthread_t *th;
    int nw = opt->workers, w, started = 0, rc = 0;

    if (nw < 1)
        nw = 1;
    if (nw > RB_MAX_WORKERS)
        nw = RB_MAX_WORKERS;
    camera_init(&cam, sc);
    job.sc = sc;
    job.cam = &cam;
    job.opt = opt;
    job.rgb = rgb;
    job.tiles_x = (sc->width + RB_TILE - 1) / RB_TILE;
    job.ntiles = (unsigned)job.tiles_x * (unsigned)((sc->height + RB_TILE - 1) / RB_TILE);
    atomic_init(&job.next, 0u);

    wks = (Worker *)calloc((size_t)nw, sizeof *wks);
    th = (pthread_t *)calloc((size_t)nw, sizeof *th);
    if (!wks || !th) {
        free(wks);
        free(th);
        return -1;
    }
    for (w = 0; w < nw; w++) {
        wks[w].job = &job;
        wks[w].ctx.sc = sc;
        wks[w].ctx.tr = tr;
        wks[w].ctx.stack = (TraceStackEnt *)malloc(tr->stack_cap * sizeof(TraceStackEnt));
        if (!wks[w].ctx.stack)
            rc = -1;
    }
    if (rc == 0) {
        /* One OS thread per worker, also for --workers 1. A thread that
         * cannot be created leaves its share to the others; with none at
         * all, the calling thread does the work as worker 0. */
        for (w = 0; w < nw; w++) {
            if (pthread_create(&th[w], NULL, worker_main, &wks[w]) != 0)
                break;
            started++;
        }
        if (started == 0)
            worker_main(&wks[0]);
        for (w = 0; w < started; w++)
            pthread_join(th[w], NULL);
        memset(st, 0, sizeof *st);
        st->workers = nw;
        for (w = 0; w < nw; w++) {
            st->primary += wks[w].ctx.primary;
            st->shadow += wks[w].ctx.shadow;
            st->secondary += wks[w].ctx.secondary;
            st->ctr.nodes += wks[w].ctx.ctr.nodes;
            st->ctr.boxes += wks[w].ctx.ctr.boxes;
            st->ctr.prims += wks[w].ctx.ctr.prims;
            st->tiles[w] = wks[w].tiles;
        }
    }
    for (w = 0; w < nw; w++)
        free(wks[w].ctx.stack);
    free(wks);
    free(th);
    return rc;
}
