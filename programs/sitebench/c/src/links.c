#include "sb_site.h"

#include <stdlib.h>
#include <string.h>

static int contains(sb_slice s, const char *lit) {
    size_t n = strlen(lit);
    for (size_t i = 0; i + n <= s.len; i++)
        if (memcmp(s.ptr + i, lit, n) == 0) return 1;
    return 0;
}

void sb_relative_url(sb_buf *out, sb_slice from, sb_slice to) {
    size_t pa = 0, pb = 0;
    for (;;) {
        const char *sa = memchr(from.ptr + pa, '/', from.len - pa);
        const char *sb = memchr(to.ptr + pb, '/', to.len - pb);
        if (!sa || !sb) break;
        size_t la = (size_t)(sa - from.ptr) - pa, lb = (size_t)(sb - to.ptr) - pb;
        if (la != lb || memcmp(from.ptr + pa, to.ptr + pb, la) != 0) break;
        pa += la + 1;
        pb += lb + 1;
    }
    for (size_t i = pa; i < from.len; i++)
        if (from.ptr[i] == '/') sb_buf_str(out, "../");
    sb_buf_push(out, to.ptr + pb, to.len - pb);
}

typedef struct {
    sb_slice *items;
    size_t count;
    size_t cap;
} seg_vec;

static void push_seg(seg_vec *v, sb_slice s) {
    SB_GROW(v->items, v->count, v->cap);
    v->items[v->count++] = s;
}

/* Resolve a page-link path (`../a.md`) from `page`; NULL if not published. */
static sb_page *resolve_path(const sb_page *page, sb_slice p, const sb_map *published, seg_vec *segs,
                             sb_buf *key) {
    segs->count = 0;
    if (p.len > 0 && p.ptr[0] == '/') {
        while (p.len > 0 && p.ptr[0] == '/') {
            p.ptr++;
            p.len--;
        }
    } else {
        size_t start = 0;
        for (size_t i = 0; i < page->url.len; i++) {
            if (page->url.ptr[i] != '/') continue;
            push_seg(segs, sb_slice_of(page->url.ptr + start, i - start));
            start = i + 1;
        }
    }
    size_t start = 0;
    for (size_t i = 0; i <= p.len; i++) {
        if (i < p.len && p.ptr[i] != '/') continue;
        sb_slice s = sb_slice_of(p.ptr + start, i - start);
        start = i + 1;
        if (s.len == 0 || sb_slice_eq(s, ".")) continue;
        if (sb_slice_eq(s, "..")) {
            if (segs->count == 0) return NULL;
            segs->count--;
        } else {
            push_seg(segs, s);
        }
    }
    if (segs->count == 0) return NULL;
    sb_buf_clear(key);
    sb_buf_str(key, "content");
    for (size_t i = 0; i < segs->count; i++) {
        sb_buf_byte(key, '/');
        sb_buf_slice(key, segs->items[i]);
    }
    sb_map_slot *slot = sb_map_get(published, sb_buf_view(key));
    return slot ? slot->ptr : NULL;
}

int sb_resolve_links(sb_page *page, const sb_map *published, unsigned long long *resolved, sb_diag *diag) {
    seg_vec segs = {0};
    sb_buf key = {0}, href = {0};
    int rc = 0;
    for (size_t i = 0; i < page->nlinks && rc == 0; i++) {
        sb_inline *nd = page->links[i].node; /* NULL: facts from the cache */
        size_t off = page->links[i].offset;
        int xref = page->links[i].xref;
        sb_slice dest = page->links[i].dest;
        if (!xref) {
            if (contains(dest, "://") || sb_slice_starts(dest, "mailto:")) {
                if (nd) nd->href = dest;
                continue;
            }
            if (dest.ptr[0] == '#') {
                if (!sb_map_get(&page->anchors, sb_slice_of(dest.ptr + 1, dest.len - 1))) {
                    rc = sb_diag_set(diag, SB_ERR_BROKEN_ANCHOR, page->path, off);
                    break;
                }
                if (nd) nd->href = dest;
                (*resolved)++;
                continue;
            }
        }
        const char *hash = memchr(dest.ptr, '#', dest.len);
        sb_slice p = hash ? sb_slice_of(dest.ptr, (size_t)(hash - dest.ptr)) : dest;
        sb_slice frag = hash ? sb_slice_of(hash + 1, dest.len - p.len - 1) : sb_slice_of("", 0);
        if (!sb_slice_ends(p, ".md")) {
            if (xref) {
                rc = sb_diag_set(diag, SB_ERR_BROKEN_LINK, page->path, off);
                break;
            }
            if (nd) nd->href = dest;
            continue;
        }
        sb_page *target = resolve_path(page, p, published, &segs, &key);
        if (!target) {
            rc = sb_diag_set(diag, SB_ERR_BROKEN_LINK, page->path, off);
            break;
        }
        if (hash && !sb_map_get(&target->anchors, frag)) {
            rc = sb_diag_set(diag, SB_ERR_BROKEN_ANCHOR, page->path, off);
            break;
        }
        (*resolved)++;
        if (!nd) continue; /* cached body already holds the href */
        sb_buf_clear(&href);
        sb_relative_url(&href, page->url, target->url);
        if (hash) {
            sb_buf_byte(&href, '#');
            sb_buf_slice(&href, frag);
        }
        nd->href = sb_arena_slice(&page->arena, sb_buf_view(&href));
        if (xref) nd->label = sb_cstr(target->path);
    }
    free(segs.items);
    sb_buf_free(&key);
    sb_buf_free(&href);
    return rc;
}
