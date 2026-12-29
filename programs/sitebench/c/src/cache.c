#define _POSIX_C_SOURCE 200809L
#include "sb_cache.h"
#include "sb_fs.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* File layout (README.md, "Cache format"):
 *   magic "SITEBC03" | payload length (u64) | payload | FNV-1a 64 (u64)
 * The checksum covers every byte before it (magic, length and payload).
 * u64 fields are 8 bytes little-endian; other integers are LEB128 varints;
 * strings are a varint length then the bytes. */

#define CACHE_FILE "siteb.cache"
#define CACHE_TMP "siteb.cache.tmp"
#define CACHE_MAGIC "SITEBC03"
#define CACHE_SCHEMA "siteb-c-cache-m3.1"

enum { F_DRAFT = 1, F_TEMPLATE_OFF = 2, F_BODY = 4, F_OUT_HASH = 8, F_ALL = 15 };

/* ---------------------------------------------------------------- writer */

static void put_u64(sb_buf *b, unsigned long long v) {
    char bytes[8];
    for (int i = 0; i < 8; i++) bytes[i] = (char)((v >> (8 * i)) & 0xff);
    sb_buf_push(b, bytes, 8);
}

static void put_var(sb_buf *b, unsigned long long v) {
    while (v >= 0x80) {
        sb_buf_byte(b, (char)(unsigned char)((v & 0x7f) | 0x80));
        v >>= 7;
    }
    sb_buf_byte(b, (char)(unsigned char)v);
}

static void put_str(sb_buf *b, sb_slice s) {
    put_var(b, s.len);
    sb_buf_push(b, s.ptr, s.len);
}

static void put_page(sb_buf *b, const sb_page *p) {
    put_str(b, sb_cstr(p->path));
    put_u64(b, p->hash);
    int flags = (p->draft ? F_DRAFT : 0) | (p->template_off >= 0 ? F_TEMPLATE_OFF : 0) |
                (p->has_body ? F_BODY : 0) | (p->has_out_hash ? F_OUT_HASH : 0);
    sb_buf_byte(b, (char)flags);
    put_str(b, p->title);
    /* zigzag weight */
    put_var(b, p->weight < 0 ? ((unsigned long long)(-(p->weight + 1)) << 1) | 1 : (unsigned long long)p->weight << 1);
    put_var(b, p->ntags);
    for (size_t i = 0; i < p->ntags; i++) put_str(b, p->tags[i]);
    put_str(b, p->template_name);
    if (p->template_off >= 0) put_var(b, (unsigned long long)p->template_off);
    put_var(b, p->anchors.count);
    for (size_t i = 0; i < p->anchors.cap; i++) {
        const sb_map_slot *s = &p->anchors.slots[i];
        if (s->key) put_str(b, sb_slice_of(s->key, s->klen));
    }
    put_str(b, p->toc_html);
    put_var(b, p->nlinks);
    for (size_t i = 0; i < p->nlinks; i++) {
        put_var(b, p->links[i].offset);
        sb_buf_byte(b, (char)p->links[i].xref);
        put_str(b, p->links[i].dest);
    }
    put_var(b, p->nterms);
    for (size_t i = 0; i < p->nterms; i++) {
        put_str(b, p->terms[i].term);
        put_var(b, p->terms[i].count);
    }
    if (p->has_body) {
        put_str(b, p->body);
        put_var(b, p->nslots);
        for (size_t i = 0; i < p->nslots; i++) {
            put_var(b, p->slots[i].at);
            put_str(b, p->slots[i].target);
        }
    }
    if (p->has_out_hash) put_u64(b, p->out_hash);
}

int sb_cache_save(const char *cache_dir, const char *out, unsigned long long conf_hash, const sb_templates *tpls,
                  sb_page *const *pages, size_t npages, const sb_cache_output *outputs, size_t noutputs) {
    sb_buf b = {0};
    sb_buf_str(&b, CACHE_MAGIC);
    put_u64(&b, 0); /* payload length, patched below */
    size_t start = b.len;
    put_str(&b, sb_cstr(CACHE_SCHEMA));
    put_str(&b, sb_cstr(out));
    put_u64(&b, conf_hash);
    put_var(&b, tpls->count);
    for (size_t i = 0; i < tpls->count; i++) {
        put_str(&b, sb_cstr(tpls->items[i]->name));
        put_u64(&b, tpls->items[i]->hash);
    }
    put_var(&b, npages);
    for (size_t i = 0; i < npages; i++) put_page(&b, pages[i]);
    put_var(&b, noutputs);
    for (size_t i = 0; i < noutputs; i++) {
        put_str(&b, outputs[i].path);
        put_u64(&b, outputs[i].hash);
    }
    unsigned long long plen = b.len - start;
    for (int i = 0; i < 8; i++) b.data[8 + i] = (char)((plen >> (8 * i)) & 0xff);
    put_u64(&b, sb_fnv1a64(b.data, b.len));

    int rc = -1;
    if (sb_mkdir_p(cache_dir) == 0) {
        char *tmp = sb_path_join(cache_dir, CACHE_TMP);
        char *dest = sb_path_join(cache_dir, CACHE_FILE);
        if (sb_write_file(tmp, b.data, b.len) == 0 && rename(tmp, dest) == 0) rc = 0;
        free(tmp);
        free(dest);
    }
    sb_buf_free(&b);
    return rc;
}

/* ---------------------------------------------------------------- reader */

typedef struct {
    const unsigned char *p, *end;
    int bad;
} reader;

static unsigned long long get_u64(reader *r) {
    if (r->end - r->p < 8) {
        r->bad = 1;
        return 0;
    }
    unsigned long long v = 0;
    for (int i = 0; i < 8; i++) v |= (unsigned long long)r->p[i] << (8 * i);
    r->p += 8;
    return v;
}

static unsigned long long get_var(reader *r) {
    unsigned long long v = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (r->p >= r->end) break;
        unsigned char c = *r->p++;
        v |= (unsigned long long)(c & 0x7f) << shift;
        if (!(c & 0x80)) return v;
    }
    r->bad = 1;
    return 0;
}

static int get_byte(reader *r) {
    if (r->p >= r->end) {
        r->bad = 1;
        return 0;
    }
    return *r->p++;
}

/* A count of items that each take at least one byte (bounds allocations). */
static size_t get_count(reader *r) {
    unsigned long long n = get_var(r);
    if (n > (unsigned long long)(r->end - r->p)) {
        r->bad = 1;
        return 0;
    }
    return (size_t)n;
}

static sb_slice get_str(reader *r) {
    size_t n = get_count(r);
    if (r->bad) return sb_slice_of("", 0);
    sb_slice s = sb_slice_of((const char *)r->p, n);
    r->p += n;
    return s;
}

static void *alloc_array(sb_arena *a, size_t n, size_t size) { return sb_arena_alloc(a, (n ? n : 1) * size); }

static sb_page *get_page(reader *r, sb_arena *a) {
    sb_page *p = sb_xmalloc(sizeof *p);
    memset(p, 0, sizeof *p);
    p->reparsed = 0;
    sb_slice path = get_str(r);
    p->path = sb_arena_dup(a, path.ptr, path.len);
    if (r->bad || path.len < strlen("content/x.md") || !sb_slice_starts(path, "content/") || !sb_slice_ends(path, ".md") ||
        memchr(path.ptr, '\0', path.len)) {
        r->bad = 1;
        return p;
    }
    sb_page_set_url(p, a);
    p->hash = get_u64(r);
    int flags = get_byte(r);
    if (flags & ~F_ALL) r->bad = 1;
    p->draft = (flags & F_DRAFT) != 0;
    p->title = get_str(r);
    unsigned long long zw = get_var(r);
    if (zw > 4000000) r->bad = 1;
    p->weight = (zw & 1) ? -(long)(zw >> 1) - 1 : (long)(zw >> 1);
    p->ntags = get_count(r);
    p->tags = alloc_array(a, p->ntags, sizeof *p->tags);
    for (size_t i = 0; i < p->ntags && !r->bad; i++) p->tags[i] = get_str(r);
    p->template_name = get_str(r);
    p->template_off = -1;
    if (flags & F_TEMPLATE_OFF) {
        unsigned long long off = get_var(r);
        if (off > 0x7fffffffull) r->bad = 1;
        else p->template_off = (long)off;
    }
    size_t nanchors = get_count(r);
    for (size_t i = 0; i < nanchors && !r->bad; i++) {
        sb_slice s = get_str(r);
        if (!r->bad) sb_map_put(&p->anchors, s, NULL);
    }
    p->toc_html = get_str(r);
    p->nlinks = get_count(r);
    p->links = alloc_array(a, p->nlinks, sizeof *p->links);
    for (size_t i = 0; i < p->nlinks && !r->bad; i++) {
        sb_link_ref *l = &p->links[i];
        l->offset = (size_t)get_var(r);
        int kind = get_byte(r);
        l->xref = kind == 1;
        l->dest = get_str(r);
        l->node = NULL;
        if (kind > 1 || l->dest.len == 0) r->bad = 1;
    }
    p->nterms = get_count(r);
    p->terms = alloc_array(a, p->nterms, sizeof *p->terms);
    for (size_t i = 0; i < p->nterms && !r->bad; i++) {
        p->terms[i].term = get_str(r);
        p->terms[i].count = (size_t)get_var(r);
    }
    if (flags & F_BODY) {
        p->has_body = 1;
        p->body = get_str(r);
        p->nslots = get_count(r);
        p->slots = alloc_array(a, p->nslots, sizeof *p->slots);
        size_t last = 0;
        for (size_t i = 0; i < p->nslots && !r->bad; i++) {
            unsigned long long at = get_var(r);
            if (at < last || at > p->body.len) r->bad = 1;
            p->slots[i].at = (size_t)at;
            last = (size_t)at;
            p->slots[i].target = get_str(r);
        }
    }
    if (flags & F_OUT_HASH) {
        p->has_out_hash = 1;
        p->out_hash = get_u64(r);
    }
    return p;
}

void sb_cache_free(sb_cache *c) {
    for (size_t i = 0; i < c->npages; i++) {
        sb_page_free(c->pages[i]);
        free(c->pages[i]);
    }
    free(c->pages);
    free(c->templates);
    free(c->outputs);
    sb_map_free(&c->template_by_name);
    sb_map_free(&c->page_by_path);
    sb_map_free(&c->output_by_path);
    sb_arena_free(&c->arena);
    free(c->data);
    memset(c, 0, sizeof *c);
}

static int parse(sb_cache *c, const char *out) {
    if (c->len < 24 || memcmp(c->data, CACHE_MAGIC, 8) != 0) return -1;
    reader hr = {(const unsigned char *)c->data + 8, (const unsigned char *)c->data + 16, 0};
    unsigned long long plen = get_u64(&hr);
    if (plen != c->len - 24) return -1;
    reader tr = {(const unsigned char *)c->data + c->len - 8, (const unsigned char *)c->data + c->len, 0};
    if (get_u64(&tr) != sb_fnv1a64(c->data, c->len - 8)) return -1;

    reader r = {(const unsigned char *)c->data + 16, (const unsigned char *)c->data + c->len - 8, 0};
    reader *rp = &r;
    sb_slice schema = get_str(rp), cached_out = get_str(rp);
    if (r.bad || !sb_slice_eq(schema, CACHE_SCHEMA) || !sb_slice_eq(cached_out, out) ||
        cached_out.len != strlen(out))
        return -1;
    c->conf_hash = get_u64(rp);

    c->ntemplates = get_count(rp);
    c->templates = sb_xmalloc((c->ntemplates ? c->ntemplates : 1) * sizeof *c->templates);
    for (size_t i = 0; i < c->ntemplates && !r.bad; i++) {
        c->templates[i].name = get_str(rp);
        c->templates[i].hash = get_u64(rp);
        if (!r.bad) sb_map_put(&c->template_by_name, c->templates[i].name, NULL)->num = i + 1;
    }

    size_t npages = get_count(rp);
    c->pages = sb_xmalloc((npages ? npages : 1) * sizeof *c->pages);
    for (size_t i = 0; i < npages && !r.bad; i++) {
        sb_page *p = get_page(rp, &c->arena);
        c->pages[c->npages++] = p;
        if (!r.bad) sb_map_put(&c->page_by_path, sb_cstr(p->path), NULL)->ptr = p;
    }

    c->noutputs = get_count(rp);
    c->outputs = sb_xmalloc((c->noutputs ? c->noutputs : 1) * sizeof *c->outputs);
    for (size_t i = 0; i < c->noutputs && !r.bad; i++) {
        c->outputs[i].path = get_str(rp);
        c->outputs[i].hash = get_u64(rp);
        if (!r.bad) sb_map_put(&c->output_by_path, c->outputs[i].path, NULL)->num = i + 1;
    }
    if (r.bad || r.p != r.end) return -1;
    return 0;
}

int sb_cache_load(sb_cache *c, const char *cache_dir, const char *out) {
    memset(c, 0, sizeof *c);
    char *path = sb_path_join(cache_dir, CACHE_FILE);
    sb_buf data = {0};
    int rc = sb_lstat_is_file(path) ? sb_read_file(path, &data) : -1;
    free(path);
    if (rc != 0) {
        sb_buf_free(&data);
        return -1;
    }
    c->data = sb_buf_take(&data, &c->len);
    if (parse(c, out) != 0) {
        sb_cache_free(c);
        return -1;
    }
    return 0;
}

unsigned long long sb_cache_template_hash(const sb_cache *c, sb_slice name, int *found) {
    sb_map_slot *s = sb_map_get(&c->template_by_name, name);
    *found = s != NULL;
    return s ? c->templates[s->num - 1].hash : 0;
}

unsigned long long sb_cache_output_hash(const sb_cache *c, sb_slice path, int *found) {
    sb_map_slot *s = sb_map_get(&c->output_by_path, path);
    *found = s != NULL;
    return s ? c->outputs[s->num - 1].hash : 0;
}

/* ---------------------------------------------------------------- size */

unsigned long long sb_dir_size(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;
    unsigned long long total = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        char *child = sb_path_join(dir, e->d_name);
        struct stat st;
        if (lstat(child, &st) == 0) {
            if (S_ISDIR(st.st_mode)) total += sb_dir_size(child);
            else total += (unsigned long long)st.st_size;
        }
        free(child);
    }
    closedir(d);
    return total;
}
