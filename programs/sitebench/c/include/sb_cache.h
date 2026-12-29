/* The incremental build cache (m3 section 2): one checksummed binary file
 * `CACHE/siteb.cache`, replaced atomically. The format is in README.md. */
#ifndef SB_CACHE_H
#define SB_CACHE_H

#include <stddef.h>
#include "sb_buf.h"
#include "sb_map.h"
#include "sb_page.h"
#include "sb_template.h"

/* A managed output file and the hash of its last written bytes. */
typedef struct {
    sb_slice path; /* relative to OUT */
    unsigned long long hash;
} sb_cache_output;

typedef struct {
    sb_slice name;
    unsigned long long hash;
} sb_cache_template;

/* A loaded cache. Every slice points into `data`, which stays alive (with
 * `arena`) until sb_cache_free, so cached page facts can be reused as-is. */
typedef struct {
    char *data;
    size_t len;
    sb_arena arena; /* cached pages' arrays and paths */
    unsigned long long conf_hash;
    sb_cache_template *templates;
    size_t ntemplates;
    sb_map template_by_name; /* name -> index + 1 in num */
    sb_page **pages;         /* facts as of the last build, in path order */
    size_t npages;
    sb_map page_by_path; /* path -> sb_page */
    sb_cache_output *outputs;
    size_t noutputs;
    sb_map output_by_path; /* path -> index + 1 in num */
} sb_cache;

/* Load CACHE/siteb.cache written for `out`. 0 when usable; -1 when missing,
 * damaged, of another schema or for another OUT (c is then empty). */
int sb_cache_load(sb_cache *c, const char *cache_dir, const char *out);
void sb_cache_free(sb_cache *c);

/* Hash of a template / output in the cache; 0 when absent (*found says which). */
unsigned long long sb_cache_template_hash(const sb_cache *c, sb_slice name, int *found);
unsigned long long sb_cache_output_hash(const sb_cache *c, sb_slice path, int *found);

/* Write the cache for this build (pages: every page, drafts included, in
 * path order). Creates CACHE, writes a temporary file there and renames it
 * over the old cache. 0 or -1 (OS error). */
int sb_cache_save(const char *cache_dir, const char *out, unsigned long long conf_hash, const sb_templates *tpls,
                  sb_page *const *pages, size_t npages, const sb_cache_output *outputs, size_t noutputs);

/* Total size of the files under `dir` (recursively, symlinks not followed). */
unsigned long long sb_dir_size(const char *dir);

#endif
