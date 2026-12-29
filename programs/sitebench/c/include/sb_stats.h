/* Work counters (m2 section 11, m3 section 6). */
#ifndef SB_STATS_H
#define SB_STATS_H

typedef struct {
    unsigned long long files_discovered;
    unsigned long long bytes_read;
    unsigned long long pages_parsed;
    unsigned long long pages_rendered;
    unsigned long long outputs_written;
    unsigned long long outputs_deleted;
    unsigned long long links_resolved;
    unsigned long long index_terms;
    unsigned long long terms_changed;
    unsigned long long cache_used;
    unsigned long long cache_bytes;
} sb_stats;

/* Write `name value` lines to `path`. 0 or -1. */
int sb_stats_write(const sb_stats *s, const char *path);

#endif
