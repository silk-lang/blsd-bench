#include "sb_render.h"
#include "sb_site.h"

#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- nav */

static int cmp_nav(const void *a, const void *b) {
    const sb_page *x = *(sb_page *const *)a, *y = *(sb_page *const *)b;
    if (x->weight != y->weight) return x->weight < y->weight ? -1 : 1;
    return sb_slice_cmp(x->url, y->url);
}

void sb_render_nav(sb_buf *out, const sb_config *conf, const sb_templates *tpls, sb_page *const *pages, size_t n) {
    sb_page **sorted = sb_xmalloc((n ? n : 1) * sizeof *sorted);
    if (n) memcpy(sorted, pages, n * sizeof *sorted);
    qsort(sorted, n, sizeof *sorted, cmp_nav);
    sb_nav_item *items = sb_xmalloc((n ? n : 1) * sizeof *items);
    sb_buf nums = {0};
    size_t *at = sb_xmalloc((n ? n : 1) * 2 * sizeof *at);
    /* decimal depth and weight of every item, stored back to back in `nums` */
    for (size_t i = 0; i < n; i++) {
        at[2 * i] = nums.len;
        sb_buf_uint(&nums, sorted[i]->ndirs);
        at[2 * i + 1] = nums.len;
        sb_buf_int(&nums, sorted[i]->weight);
    }
    for (size_t i = 0; i < n; i++) {
        const sb_page *p = sorted[i];
        size_t end = i + 1 < n ? at[2 * i + 2] : nums.len;
        items[i].title = p->title;
        items[i].url = p->url;
        items[i].depth = sb_slice_of(nums.data + at[2 * i], at[2 * i + 1] - at[2 * i]);
        items[i].weight = sb_slice_of(nums.data + at[2 * i + 1], end - at[2 * i + 1]);
        items[i].tags = p->tags;
        items[i].ntags = p->ntags;
    }
    sb_nav_scope ns;
    ns.site_title = conf->title;
    ns.base_url = conf->base_url;
    ns.root = sb_slice_of("", 0);
    ns.items = items;
    ns.nitems = n;
    sb_scope scope;
    scope.kind = SB_SCOPE_NAV;
    scope.data = &ns;
    scope.outer = NULL;
    sb_template_render(sb_templates_find(tpls, sb_cstr("nav")), &scope, out);
    sb_buf_free(&nums);
    free(at);
    free(items);
    free(sorted);
}

/* ---------------------------------------------------------------- sitemap */

void sb_render_sitemap(sb_buf *out, const sb_config *conf, sb_page *const *by_url, size_t n) {
    sb_buf_str(out, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    "<urlset xmlns=\"http://www.sitemaps.org/schemas/sitemap/0.9\">\n");
    for (size_t i = 0; i < n; i++) {
        sb_buf_str(out, "<url><loc>");
        sb_escape_xml(out, conf->base_url);
        sb_escape_xml(out, by_url[i]->url);
        sb_buf_str(out, "</loc></url>\n");
    }
    sb_buf_str(out, "</urlset>\n");
}

/* ---------------------------------------------------------------- search */

typedef struct {
    sb_slice term;
    size_t *pairs; /* page number, count */
    size_t n, cap;
} posting;

static int cmp_posting(const void *a, const void *b) {
    return sb_slice_cmp(((const posting *)a)->term, ((const posting *)b)->term);
}

size_t sb_render_search(sb_buf *out, sb_page *const *by_url, size_t n) {
    sb_map index = {0};
    posting *posts = NULL;
    size_t nposts = 0, cap = 0;
    for (size_t idx = 0; idx < n; idx++) {
        const sb_page *p = by_url[idx];
        for (size_t k = 0; k < p->nterms; k++) {
            int inserted;
            sb_map_slot *s = sb_map_put(&index, p->terms[k].term, &inserted);
            if (inserted) {
                SB_GROW(posts, nposts, cap);
                memset(&posts[nposts], 0, sizeof posts[nposts]);
                posts[nposts].term = p->terms[k].term;
                s->num = nposts++;
            }
            posting *ps = &posts[s->num];
            if (ps->n + 2 > ps->cap) {
                ps->cap = ps->cap ? ps->cap * 2 : 8;
                ps->pairs = sb_xrealloc(ps->pairs, ps->cap * sizeof *ps->pairs);
            }
            ps->pairs[ps->n++] = idx;
            ps->pairs[ps->n++] = p->terms[k].count;
        }
    }
    sb_map_free(&index);
    if (nposts > 1) qsort(posts, nposts, sizeof *posts, cmp_posting);

    sb_buf_str(out, "{\"pages\":[\n");
    for (size_t i = 0; i < n; i++) {
        if (i > 0) sb_buf_str(out, ",\n");
        sb_buf_str(out, "{\"url\":");
        sb_json_string(out, by_url[i]->url);
        sb_buf_str(out, ",\"title\":");
        sb_json_string(out, by_url[i]->title);
        sb_buf_byte(out, '}');
    }
    sb_buf_str(out, "\n],\"terms\":[\n");
    for (size_t i = 0; i < nposts; i++) {
        if (i > 0) sb_buf_str(out, ",\n");
        sb_buf_byte(out, '[');
        sb_json_string(out, posts[i].term);
        sb_buf_str(out, ",[");
        for (size_t k = 0; k < posts[i].n; k += 2) {
            if (k > 0) sb_buf_byte(out, ',');
            sb_buf_byte(out, '[');
            sb_buf_uint(out, posts[i].pairs[k]);
            sb_buf_byte(out, ',');
            sb_buf_uint(out, posts[i].pairs[k + 1]);
            sb_buf_byte(out, ']');
        }
        sb_buf_str(out, "]]");
        free(posts[i].pairs);
    }
    sb_buf_str(out, "\n]}\n");
    free(posts);
    return nposts;
}
