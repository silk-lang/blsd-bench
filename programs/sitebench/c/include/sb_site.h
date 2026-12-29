/* Site-wide phases: site.conf, link resolution across pages, and the global
 * outputs (nav, sitemap, search index) derived from per-page facts. */
#ifndef SB_SITE_H
#define SB_SITE_H

#include <stddef.h>
#include "sb_buf.h"
#include "sb_diag.h"
#include "sb_map.h"
#include "sb_page.h"
#include "sb_template.h"

typedef struct {
    char *data; /* owned file bytes */
    size_t len;
    sb_slice title;
    sb_slice base_url;
} sb_config;

/* Validate and parse site.conf (takes `data`). 0, or -1 with `diag` set. */
int sb_parse_config(sb_config *conf, char *data, size_t len, sb_diag *diag);
void sb_config_free(sb_config *conf);

/* Resolve the links of a published page against `published` (page path ->
 * sb_page). Adds the number of resolved internal links to *resolved. */
int sb_resolve_links(sb_page *page, const sb_map *published, unsigned long long *resolved, sb_diag *diag);

/* The relative URL from page URL `from` to page URL `to`. */
void sb_relative_url(sb_buf *out, sb_slice from, sb_slice to);

/* Global outputs over the published pages (in path order). */
void sb_render_nav(sb_buf *out, const sb_config *conf, const sb_templates *tpls, sb_page *const *pages, size_t n);
void sb_render_sitemap(sb_buf *out, const sb_config *conf, sb_page *const *by_url, size_t n);
/* Returns the number of distinct terms. */
size_t sb_render_search(sb_buf *out, sb_page *const *by_url, size_t n);

#endif
