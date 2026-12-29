/* siteb: thin command-line front end over the siteb library. */
#include "siteb.h"

#include <stdio.h>
#include <string.h>

static int usage(void) {
    fputs("error usage - 0\n", stderr);
    return 2;
}

int main(int argc, char **argv) {
    if (argc < 3 || strcmp(argv[1], "build") != 0 || argv[2][0] == '\0') return usage();
    sb_options opts;
    memset(&opts, 0, sizeof opts);
    opts.src = argv[2];
    const char *mode = NULL;
    for (int i = 3; i < argc; i += 2) {
        const char **slot;
        if (strcmp(argv[i], "--out") == 0) slot = &opts.out;
        else if (strcmp(argv[i], "--cache") == 0) slot = &opts.cache;
        else if (strcmp(argv[i], "--mode") == 0) slot = &mode;
        else if (strcmp(argv[i], "--stats") == 0) slot = &opts.stats_path;
        else return usage();
        if (*slot || i + 1 >= argc || argv[i + 1][0] == '\0') return usage();
        *slot = argv[i + 1];
    }
    if (!opts.out || !opts.cache) return usage();
    if (!mode || strcmp(mode, "full") == 0) opts.mode = SB_MODE_FULL;
    else if (strcmp(mode, "incremental") == 0) opts.mode = SB_MODE_INCREMENTAL;
    else return usage();

    sb_stats stats;
    sb_diag diag;
    memset(&diag, 0, sizeof diag);
    if (sb_build(&opts, &stats, &diag) != 0) {
        fprintf(stderr, "error %s %s %lu\n", sb_err_name(diag.category), diag.path ? diag.path : "-",
                (unsigned long)diag.offset);
        sb_diag_free(&diag);
        return 1;
    }
    return 0;
}
