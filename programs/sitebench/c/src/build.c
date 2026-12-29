#define _POSIX_C_SOURCE 200809L
#include "siteb.h"
#include "sb_buf.h"
#include "sb_cache.h"
#include "sb_fs.h"
#include "sb_map.h"
#include "sb_page.h"
#include "sb_render.h"
#include "sb_site.h"
#include "sb_template.h"
#include "sb_text.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Build phases (each finishes before the next starts):
 *   1. inputs present; cache (incremental mode); site.conf; templates
 *      parsed and checked
 *   2. per page: read and hash; facts from the cache when the hash is
 *      unchanged, else validate, parse, derive facts
 *   3. published set, output collisions, link resolution (from facts)
 *   4. render the pages that need it (m3 section 5); nav, sitemap and search
 *      from per-page facts; decide which outputs to write
 *   5. write OUT, delete stale outputs, save the cache, then the stats file */

typedef struct {
    char *rel; /* relative output path */
    char *data;
    size_t len;
} sb_output;

typedef struct {
    sb_output *items;
    size_t count;
    size_t cap;
} sb_outputs;

static void outputs_push(sb_outputs *o, const char *rel, sb_buf *data) {
    SB_GROW(o->items, o->count, o->cap);
    sb_output *x = &o->items[o->count++];
    x->rel = sb_xstrdup(rel);
    x->data = sb_buf_take(data, &x->len);
}

static void outputs_free(sb_outputs *o) {
    for (size_t i = 0; i < o->count; i++) {
        free(o->items[i].rel);
        free(o->items[i].data);
    }
    free(o->items);
    memset(o, 0, sizeof *o);
}

typedef struct {
    sb_page **items;
    size_t count;
    size_t cap;
} page_vec;

/* Read SRC/REL whole, counting it. */
static int read_input(const char *src, const char *rel, sb_buf *data, sb_stats *stats, sb_diag *diag) {
    char *abs = sb_path_join(src, rel);
    int rc = sb_read_file(abs, data);
    free(abs);
    if (rc != 0) return sb_diag_set(diag, SB_ERR_IO, rel, 0);
    stats->files_discovered++;
    stats->bytes_read += data->len;
    return 0;
}

static int check_present(const char *src, sb_diag *diag) {
    static const char *const files[] = {"site.conf", "content", "templates/page.html", "templates/nav.html"};
    for (size_t i = 0; i < 4; i++) {
        char *abs = sb_path_join(src, files[i]);
        int ok = i == 1 ? sb_lstat_is_dir(abs) : sb_lstat_is_file(abs);
        free(abs);
        if (!ok) return sb_diag_set(diag, SB_ERR_MISSING_INPUT, files[i], 0);
    }
    return 0;
}

static int load_config(const char *src, sb_config *conf, sb_stats *stats, sb_diag *diag) {
    sb_buf data = {0};
    if (read_input(src, "site.conf", &data, stats, diag) != 0) {
        sb_buf_free(&data);
        return -1;
    }
    size_t len;
    char *bytes = sb_buf_take(&data, &len);
    return sb_parse_config(conf, bytes, len, diag);
}

static int load_templates(const char *src, sb_templates *tpls, sb_stats *stats, sb_diag *diag) {
    sb_strlist names = {0};
    char *dir = sb_path_join(src, "templates");
    int rc = sb_list_files(dir, ".html", &names);
    free(dir);
    if (rc != 0) {
        sb_strlist_free(&names);
        return sb_diag_set(diag, SB_ERR_IO, "templates", 0);
    }
    sb_strlist_sort(&names); /* by file name, as the reference reads them */
    sb_buf data = {0};
    for (size_t i = 0; i < names.count && rc == 0; i++) {
        const char *fname = names.items[i];
        size_t flen = strlen(fname);
        char *rel = sb_path_join("templates", fname);
        if (!sb_is_name(sb_slice_of(fname, flen - 5))) {
            rc = sb_diag_set(diag, SB_ERR_BAD_PATH, rel, 0);
        } else if ((rc = read_input(src, rel, &data, stats, diag)) == 0) {
            long bad = sb_utf8_first_invalid(data.data, data.len);
            if (bad >= 0) {
                rc = sb_diag_set(diag, SB_ERR_BAD_UTF8, rel, (size_t)bad);
            } else {
                sb_template *t = sb_xmalloc(sizeof *t);
                memset(t, 0, sizeof *t);
                t->name = sb_xmalloc(flen - 4);
                memcpy(t->name, fname, flen - 5);
                t->name[flen - 5] = '\0';
                t->path = rel;
                rel = NULL;
                size_t len;
                char *bytes = sb_buf_take(&data, &len);
                t->hash = sb_fnv1a64(bytes, len);
                sb_templates_add(tpls, t);
                rc = sb_template_parse(t, bytes, len, diag);
            }
        }
        free(rel);
    }
    sb_buf_free(&data);
    sb_strlist_free(&names);
    if (rc != 0) return rc;
    return sb_templates_check(tpls, diag);
}

/* Every directory name and the file stem consist of a-z 0-9 _ -. */
static int valid_page_path(const char *rel) {
    size_t skip = strlen("content/"), n = strlen(rel) - 3, start = skip;
    for (size_t i = skip; i <= n; i++) {
        if (i < n && rel[i] != '/') continue;
        if (!sb_is_name(sb_slice_of(rel + start, i - start))) return 0;
        start = i + 1;
    }
    return 1;
}

static int valid_page_template(const sb_templates *tpls, sb_slice name) {
    return sb_templates_find(tpls, name) != NULL && !sb_slice_eq(name, "nav") && !(name.len > 0 && name.ptr[0] == '_');
}

/* Pages in path order. A page whose hash matches the cache reuses the cached
 * facts (owned by the cache); every other page is parsed (owned by `pages`,
 * marked `reparsed`). */
static int load_pages(const char *src, const sb_templates *tpls, const sb_cache *old, page_vec *pages,
                      sb_stats *stats, sb_diag *diag) {
    sb_strlist rels = {0};
    char *err_rel = NULL;
    if (sb_discover(src, "content", &rels, &err_rel) != 0) {
        int rc = sb_diag_set(diag, SB_ERR_IO, err_rel, 0);
        free(err_rel);
        sb_strlist_free(&rels);
        return rc;
    }
    sb_strlist_sort(&rels);
    int rc = 0;
    sb_buf data = {0};
    for (size_t i = 0; i < rels.count && rc == 0; i++) {
        const char *rel = rels.items[i];
        if (!valid_page_path(rel)) {
            rc = sb_diag_set(diag, SB_ERR_BAD_PATH, rel, 0);
            break;
        }
        if ((rc = read_input(src, rel, &data, stats, diag)) != 0) break;
        unsigned long long h = sb_fnv1a64(data.data, data.len);
        sb_map_slot *cs = old ? sb_map_get(&old->page_by_path, sb_cstr(rel)) : NULL;
        sb_page *cp = cs ? cs->ptr : NULL;
        if (cp && cp->hash == h && (cp->draft || (cp->has_body && cp->has_out_hash))) {
            /* unchanged: no syntax errors possible, but its template may be gone */
            if (cp->template_off >= 0 && !valid_page_template(tpls, cp->template_name)) {
                rc = sb_diag_set(diag, SB_ERR_BAD_VALUE, rel, (size_t)cp->template_off);
                break;
            }
            cp->tpl = sb_templates_find(tpls, cp->template_name);
            SB_GROW(pages->items, pages->count, pages->cap);
            pages->items[pages->count++] = cp;
            continue;
        }
        long bad = sb_utf8_first_invalid(data.data, data.len);
        if (bad >= 0) {
            rc = sb_diag_set(diag, SB_ERR_BAD_UTF8, rel, (size_t)bad);
            break;
        }
        sb_page *page = sb_xmalloc(sizeof *page);
        memset(page, 0, sizeof *page);
        page->reparsed = 1;
        page->hash = h;
        page->path = sb_arena_dup(&page->arena, rel, strlen(rel));
        page->data = sb_buf_take(&data, &page->len);
        SB_GROW(pages->items, pages->count, pages->cap);
        pages->items[pages->count++] = page;
        rc = sb_parse_page(page, tpls, diag);
        if (rc == 0) stats->pages_parsed++;
    }
    sb_buf_free(&data);
    sb_strlist_free(&rels);
    return rc;
}

static int cmp_url(const void *a, const void *b) {
    return sb_slice_cmp((*(sb_page *const *)a)->url, (*(sb_page *const *)b)->url);
}

/* Render a parsed page's body once, keeping xref labels as slots. */
static void render_body(sb_page *p, sb_buf *scratch, sb_slots *slots) {
    sb_buf_clear(scratch);
    slots->count = 0;
    sb_render_blocks(scratch, slots, &p->blocks);
    p->body = sb_arena_slice(&p->arena, sb_buf_view(scratch));
    p->nslots = slots->count;
    p->slots = sb_arena_alloc(&p->arena, (slots->count ? slots->count : 1) * sizeof *p->slots);
    for (size_t i = 0; i < slots->count; i++) {
        p->slots[i].at = slots->items[i].at;
        p->slots[i].target = sb_arena_slice(&p->arena, slots->items[i].target);
    }
    p->has_body = 1;
}

static const sb_page *published_page(const sb_map *published, sb_slice path) {
    sb_map_slot *s = sb_map_get(published, path);
    return s ? s->ptr : NULL;
}

/* The body with every slot filled with its target's current (escaped) title. */
static void fill_body(sb_buf *out, const sb_page *p, const sb_map *published) {
    size_t at = 0;
    for (size_t i = 0; i < p->nslots; i++) {
        sb_buf_push(out, p->body.ptr + at, p->slots[i].at - at);
        at = p->slots[i].at;
        const sb_page *t = published_page(published, p->slots[i].target);
        if (t) sb_escape_text(out, t->title);
    }
    sb_buf_push(out, p->body.ptr + at, p->body.len - at);
}

static int xref_title_changed(const sb_page *p, const sb_map *published) {
    for (size_t i = 0; i < p->nslots; i++) {
        const sb_page *t = published_page(published, p->slots[i].target);
        if (t && t->title_changed) return 1;
    }
    return 0;
}

static void render_page(const sb_page *p, const sb_config *conf, const sb_map *published, sb_buf *scratch,
                        sb_buf *out) {
    /* scratch holds, back to back: body, root, weight */
    sb_buf_clear(scratch);
    fill_body(scratch, p, published);
    size_t root_at = scratch->len;
    for (size_t i = 0; i < p->ndirs; i++) sb_buf_str(scratch, "../");
    size_t weight_at = scratch->len;
    sb_buf_int(scratch, p->weight);
    const char *d = scratch->data;
    sb_page_scope ps;
    ps.site_title = conf->title;
    ps.base_url = conf->base_url;
    ps.body = sb_slice_of(d, root_at);
    ps.toc = p->toc_html;
    ps.root = sb_slice_of(d + root_at, weight_at - root_at);
    ps.weight = sb_slice_of(d + weight_at, scratch->len - weight_at);
    ps.url = p->url;
    ps.title = p->title;
    ps.tags = p->tags;
    ps.ntags = p->ntags;
    sb_scope scope;
    scope.kind = SB_SCOPE_PAGE;
    scope.data = &ps;
    scope.outer = NULL;
    sb_template_render(p->tpl, &scope, out);
}

typedef struct {
    sb_cache_output *items;
    size_t count;
    size_t cap;
} managed_vec;

/* Is OUT/rel a regular file (not a symlink)? */
static int output_is_file(const char *out_dir, sb_slice rel) {
    char *dest = sb_path_join(out_dir, rel.ptr);
    int ok = sb_lstat_is_file(dest);
    free(dest);
    return ok;
}

/* Record managed output `rel` (NUL-terminated) with the hash of `data`, and
 * queue its write unless the cache says OUT already holds these bytes. */
static unsigned long long emit(const sb_cache *old, int is_file, sb_slice rel, sb_buf *data, managed_vec *managed,
                               sb_outputs *writes) {
    unsigned long long h = sb_fnv1a64(data->data, data->len);
    int found = 0;
    unsigned long long oh = old ? sb_cache_output_hash(old, rel, &found) : 0;
    if (!old || !found || oh != h || !is_file) outputs_push(writes, rel.ptr, data);
    SB_GROW(managed->items, managed->count, managed->cap);
    managed->items[managed->count].path = rel;
    managed->items[managed->count].hash = h;
    managed->count++;
    return h;
}

/* Distinct terms whose count changed for some page URL (m3 section 6). */
static void diff_terms(sb_map *changed, const sb_page *before, const sb_page *after, sb_map *tmp) {
    sb_map_free(tmp);
    if (before)
        for (size_t i = 0; i < before->nterms; i++) sb_map_put(tmp, before->terms[i].term, NULL)->num = before->terms[i].count;
    if (after) {
        for (size_t i = 0; i < after->nterms; i++) {
            sb_map_slot *s = sb_map_get(tmp, after->terms[i].term);
            if (!s || s->num != after->terms[i].count) sb_map_put(changed, after->terms[i].term, NULL);
            if (s) s->ptr = s; /* seen */
        }
    }
    for (size_t i = 0; i < tmp->cap; i++) {
        sb_map_slot *s = &tmp->slots[i];
        if (s->key && !s->ptr) sb_map_put(changed, sb_slice_of(s->key, s->klen), NULL);
    }
}

static unsigned long long count_terms_changed(const sb_cache *old, const page_vec *pub, const sb_map *published) {
    sb_map changed = {0}, tmp = {0};
    for (size_t i = 0; i < pub->count; i++) {
        const sb_page *p = pub->items[i];
        if (!p->reparsed) continue; /* unchanged source: same terms */
        sb_map_slot *s = sb_map_get(&old->page_by_path, sb_cstr(p->path));
        const sb_page *op = s ? s->ptr : NULL;
        diff_terms(&changed, op && !op->draft ? op : NULL, p, &tmp);
    }
    for (size_t i = 0; i < old->npages; i++) {
        const sb_page *op = old->pages[i];
        if (op->draft || sb_map_get(published, sb_cstr(op->path))) continue;
        diff_terms(&changed, op, NULL, &tmp); /* deleted or drafted */
    }
    unsigned long long n = changed.count;
    sb_map_free(&changed);
    sb_map_free(&tmp);
    return n;
}

static int cmp_slice(const void *a, const void *b) { return sb_slice_cmp(*(const sb_slice *)a, *(const sb_slice *)b); }

/* Delete the outputs the cache lists that this build does not produce, in
 * ascending path order, when they are regular files. */
static int delete_stale(const sb_cache *old, const managed_vec *managed, const char *out_dir, sb_stats *stats,
                        sb_diag *diag) {
    sb_map now = {0};
    for (size_t i = 0; i < managed->count; i++) sb_map_put(&now, managed->items[i].path, NULL);
    sb_slice *stale = sb_xmalloc((old->noutputs ? old->noutputs : 1) * sizeof *stale);
    size_t n = 0;
    for (size_t i = 0; i < old->noutputs; i++)
        if (!sb_map_get(&now, old->outputs[i].path)) stale[n++] = old->outputs[i].path;
    sb_map_free(&now);
    if (n > 1) qsort(stale, n, sizeof *stale, cmp_slice);
    int rc = 0;
    sb_buf dest = {0};
    for (size_t i = 0; i < n && rc == 0; i++) {
        sb_buf_clear(&dest);
        sb_buf_str(&dest, out_dir);
        sb_buf_byte(&dest, '/');
        sb_buf_slice(&dest, stale[i]);
        if (!sb_lstat_is_file(dest.data)) continue;
        if (unlink(dest.data) != 0) rc = sb_diag_set(diag, SB_ERR_IO, out_dir, 0);
        else stats->outputs_deleted++;
    }
    sb_buf_free(&dest);
    free(stale);
    return rc;
}

static int write_outputs(const char *out_dir, const sb_outputs *outs, sb_stats *stats, sb_diag *diag) {
    for (size_t i = 0; i < outs->count; i++) {
        char *dest = sb_path_join(out_dir, outs->items[i].rel);
        char *slash = strrchr(dest, '/');
        int rc = 0;
        *slash = '\0';
        if (sb_mkdir_p(dest) != 0) rc = -1;
        *slash = '/';
        if (rc == 0 && sb_write_file(dest, outs->items[i].data, outs->items[i].len) != 0) rc = -1;
        free(dest);
        if (rc != 0) return sb_diag_set(diag, SB_ERR_IO, out_dir, 0);
        stats->outputs_written++;
    }
    return 0;
}

int sb_build(const sb_options *opts, sb_stats *stats, sb_diag *diag) {
    memset(stats, 0, sizeof *stats);
    if (check_present(opts->src, diag) != 0) return -1;

    int rc = 0;
    sb_cache cache;
    memset(&cache, 0, sizeof cache);
    const sb_cache *old = NULL;
    if (opts->mode == SB_MODE_INCREMENTAL && sb_cache_load(&cache, opts->cache, opts->out) == 0) old = &cache;
    stats->cache_used = old != NULL;

    sb_config conf;
    memset(&conf, 0, sizeof conf);
    sb_templates tpls;
    memset(&tpls, 0, sizeof tpls);
    page_vec pages = {0};
    sb_map published = {0};
    page_vec pub = {0};
    sb_page **by_url = NULL;
    sb_outputs writes = {0};
    managed_vec managed = {0};
    sb_slots slots = {0};
    sb_buf scratch = {0}, html = {0};

    if ((rc = load_config(opts->src, &conf, stats, diag)) != 0) goto done;
    unsigned long long conf_hash = sb_fnv1a64(conf.data, conf.len);
    if ((rc = load_templates(opts->src, &tpls, stats, diag)) != 0) goto done;
    if ((rc = load_pages(opts->src, &tpls, old, &pages, stats, diag)) != 0) goto done;

    /* published pages in path order */
    for (size_t i = 0; i < pages.count; i++) {
        sb_page *p = pages.items[i];
        if (p->draft) continue;
        SB_GROW(pub.items, pub.count, pub.cap);
        pub.items[pub.count++] = p;
        sb_map_put(&published, sb_cstr(p->path), NULL)->ptr = p;
    }
    for (size_t i = 0; i < pub.count; i++) {
        sb_slice u = pub.items[i]->url;
        if (sb_slice_eq(u, "nav.html") || sb_slice_eq(u, "search.json") || sb_slice_eq(u, "sitemap.xml")) {
            rc = sb_diag_set(diag, SB_ERR_OUTPUT_COLLISION, pub.items[i]->path, 0);
            goto done;
        }
    }
    for (size_t i = 0; i < pub.count; i++)
        if ((rc = sb_resolve_links(pub.items[i], &published, &stats->links_resolved, diag)) != 0) goto done;

    /* what changed since the cache (m3 section 5) */
    int conf_changed = !old || old->conf_hash != conf_hash;
    for (size_t i = 0; i < tpls.count; i++) {
        int found = 0;
        unsigned long long h = old ? sb_cache_template_hash(old, sb_cstr(tpls.items[i]->name), &found) : 0;
        tpls.items[i]->changed = !found || h != tpls.items[i]->hash;
    }
    sb_templates_closure(&tpls);
    if (old) {
        for (size_t i = 0; i < pub.count; i++) {
            sb_page *p = pub.items[i];
            sb_map_slot *s = sb_map_get(&old->page_by_path, sb_cstr(p->path));
            const sb_page *op = s ? s->ptr : NULL;
            p->title_changed = op && !op->draft && !sb_slice_same(op->title, p->title);
        }
    }

    /* render pages that need it */
    for (size_t i = 0; i < pub.count; i++) {
        sb_page *p = pub.items[i];
        if (p->reparsed) render_body(p, &scratch, &slots);
        int is_file = old ? output_is_file(opts->out, p->url) : 0;
        int need = !old || p->reparsed || conf_changed || p->tpl->closure_changed || !is_file ||
                   xref_title_changed(p, &published);
        if (!need) {
            SB_GROW(managed.items, managed.count, managed.cap);
            managed.items[managed.count].path = p->url;
            managed.items[managed.count].hash = p->out_hash;
            managed.count++;
            continue;
        }
        sb_buf_clear(&html);
        render_page(p, &conf, &published, &scratch, &html);
        stats->pages_rendered++;
        p->out_hash = emit(old, is_file, p->url, &html, &managed, &writes);
        p->has_out_hash = 1;
    }

    /* global outputs, always recomputed from facts */
    sb_buf_clear(&html);
    sb_render_nav(&html, &conf, &tpls, pub.items, pub.count);
    emit(old, old ? output_is_file(opts->out, sb_cstr("nav.html")) : 0, sb_cstr("nav.html"), &html, &managed,
         &writes);
    by_url = sb_xmalloc((pub.count ? pub.count : 1) * sizeof *by_url);
    if (pub.count) memcpy(by_url, pub.items, pub.count * sizeof *by_url);
    qsort(by_url, pub.count, sizeof *by_url, cmp_url);
    sb_buf_clear(&html);
    stats->index_terms = sb_render_search(&html, by_url, pub.count);
    emit(old, old ? output_is_file(opts->out, sb_cstr("search.json")) : 0, sb_cstr("search.json"), &html, &managed,
         &writes);
    sb_buf_clear(&html);
    sb_render_sitemap(&html, &conf, by_url, pub.count);
    emit(old, old ? output_is_file(opts->out, sb_cstr("sitemap.xml")) : 0, sb_cstr("sitemap.xml"), &html, &managed,
         &writes);

    stats->terms_changed = old ? count_terms_changed(old, &pub, &published) : stats->index_terms;

    /* every input check has passed: write, delete stale outputs, save the cache */
    if (sb_mkdir_p(opts->out) != 0) {
        rc = sb_diag_set(diag, SB_ERR_IO, opts->out, 0);
        goto done;
    }
    if ((rc = write_outputs(opts->out, &writes, stats, diag)) != 0) goto done;
    if (old && (rc = delete_stale(old, &managed, opts->out, stats, diag)) != 0) goto done;
    if (sb_cache_save(opts->cache, opts->out, conf_hash, &tpls, pages.items, pages.count, managed.items,
                      managed.count) != 0) {
        rc = sb_diag_set(diag, SB_ERR_IO, opts->cache, 0);
        goto done;
    }
    stats->cache_bytes = sb_dir_size(opts->cache);
    if (opts->stats_path && sb_stats_write(stats, opts->stats_path) != 0)
        rc = sb_diag_set(diag, SB_ERR_IO, opts->stats_path, 0);

done:
    sb_buf_free(&scratch);
    sb_buf_free(&html);
    free(slots.items);
    outputs_free(&writes);
    free(managed.items);
    free(by_url);
    free(pub.items);
    sb_map_free(&published);
    for (size_t i = 0; i < pages.count; i++) {
        if (!pages.items[i]->reparsed) continue; /* owned by the cache */
        sb_page_free(pages.items[i]);
        free(pages.items[i]);
    }
    free(pages.items);
    sb_templates_free(&tpls);
    sb_config_free(&conf);
    sb_cache_free(&cache);
    return rc;
}
