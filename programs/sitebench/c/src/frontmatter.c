#include "sb_page.h"
#include "sb_template.h"

#include <stdlib.h>
#include <string.h>

/* `-?[0-9]+`, no leading zeros, no `-0`, |n| <= 1000000. */
static int parse_weight(sb_slice v, long *out) {
    int neg = v.len > 0 && v.ptr[0] == '-';
    sb_slice d = neg ? sb_slice_of(v.ptr + 1, v.len - 1) : v;
    if (d.len == 0 || d.len > 7) return 0;
    long n = 0;
    for (size_t i = 0; i < d.len; i++) {
        if (d.ptr[i] < '0' || d.ptr[i] > '9') return 0;
        n = n * 10 + (d.ptr[i] - '0');
    }
    if ((d.len > 1 && d.ptr[0] == '0') || (neg && n == 0) || n > 1000000) return 0;
    *out = neg ? -n : n;
    return 1;
}

static sb_slice trim_spaces(sb_slice s) {
    while (s.len && s.ptr[0] == ' ') {
        s.ptr++;
        s.len--;
    }
    while (s.len && s.ptr[s.len - 1] == ' ') s.len--;
    return s;
}

static int is_tag(sb_slice s) {
    if (s.len == 0) return 0;
    for (size_t i = 0; i < s.len; i++) {
        char c = s.ptr[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return 0;
    }
    return 1;
}

/* `[a, b]` -> tags in the page arena. */
static int parse_tags(sb_page *page, sb_slice v) {
    if (v.len < 2 || v.ptr[0] != '[' || v.ptr[v.len - 1] != ']') return 0;
    sb_slice inner = sb_slice_of(v.ptr + 1, v.len - 2);
    if (trim_spaces(inner).len == 0) {
        page->tags = NULL;
        page->ntags = 0;
        return 1;
    }
    size_t parts = 1;
    for (size_t i = 0; i < inner.len; i++)
        if (inner.ptr[i] == ',') parts++;
    sb_slice *tags = sb_arena_alloc(&page->arena, parts * sizeof *tags);
    size_t n = 0, start = 0;
    for (size_t i = 0; i <= inner.len; i++) {
        if (i < inner.len && inner.ptr[i] != ',') continue;
        sb_slice t = trim_spaces(sb_slice_of(inner.ptr + start, i - start));
        if (!is_tag(t)) return 0;
        for (size_t k = 0; k < n; k++)
            if (sb_slice_same(tags[k], t)) return 0;
        tags[n++] = t;
        start = i + 1;
    }
    page->tags = tags;
    page->ntags = n;
    return 1;
}

enum { K_TITLE = 1, K_WEIGHT = 2, K_TAGS = 4, K_DRAFT = 8, K_TEMPLATE = 16 };

static int key_bit(sb_slice key) {
    if (sb_slice_eq(key, "title")) return K_TITLE;
    if (sb_slice_eq(key, "weight")) return K_WEIGHT;
    if (sb_slice_eq(key, "tags")) return K_TAGS;
    if (sb_slice_eq(key, "draft")) return K_DRAFT;
    if (sb_slice_eq(key, "template")) return K_TEMPLATE;
    return 0;
}

int sb_parse_page(sb_page *page, const sb_templates *tpls, sb_diag *diag) {
    sb_split_lines(page->data, page->len, &page->lines);
    const sb_lines *lines = &page->lines;
    page->template_name = sb_cstr("page");
    page->template_off = -1;
    if (lines->count == 0 || !sb_slice_eq(sb_line_slice(page->data, lines->items[0]), "---"))
        return sb_diag_set(diag, SB_ERR_FRONT_MATTER, page->path, 0);
    int seen = 0;
    size_t i = 1;
    for (;; i++) {
        if (i >= lines->count) return sb_diag_set(diag, SB_ERR_FRONT_MATTER, page->path, page->len);
        sb_slice line = sb_line_slice(page->data, lines->items[i]);
        size_t off = lines->items[i].start;
        if (sb_slice_eq(line, "---")) {
            if (!(seen & K_TITLE)) return sb_diag_set(diag, SB_ERR_MISSING_TITLE, page->path, off);
            break;
        }
        if (sb_is_blank(line)) continue;
        sb_slice key, value;
        int bit;
        if (!sb_parse_entry(line, &key, &value) || (bit = key_bit(key)) == 0 || (seen & bit))
            return sb_diag_set(diag, SB_ERR_FRONT_MATTER, page->path, off);
        int ok = 0;
        switch (bit) {
        case K_TITLE:
            ok = value.len > 0;
            page->title = value;
            break;
        case K_WEIGHT: ok = parse_weight(value, &page->weight); break;
        case K_TAGS: ok = parse_tags(page, value); break;
        case K_DRAFT:
            ok = sb_slice_eq(value, "true") || sb_slice_eq(value, "false");
            page->draft = sb_slice_eq(value, "true");
            break;
        case K_TEMPLATE:
            ok = sb_templates_find(tpls, value) != NULL && !sb_slice_eq(value, "nav") && value.ptr[0] != '_';
            page->template_name = value;
            page->template_off = (long)off;
            break;
        }
        if (!ok) return sb_diag_set(diag, SB_ERR_BAD_VALUE, page->path, off);
        seen |= bit;
    }
    page->tpl = sb_templates_find(tpls, page->template_name);
    if (sb_parse_body(page, i + 1, diag) != 0) return -1;

    sb_page_set_url(page, &page->arena);
    sb_page_facts(page);
    return 0;
}

void sb_page_set_url(sb_page *page, sb_arena *arena) {
    /* `content/a/b.md` -> `a/b.html` */
    size_t plen = strlen(page->path), skip = strlen("content/");
    sb_buf u = {0};
    sb_buf_push(&u, page->path + skip, plen - skip - 3);
    sb_buf_str(&u, ".html");
    page->url = sb_arena_slice(arena, sb_buf_view(&u));
    sb_buf_free(&u);
    page->ndirs = 0;
    for (size_t k = 0; k < page->url.len; k++)
        if (page->url.ptr[k] == '/') page->ndirs++;
}

void sb_page_free(sb_page *page) {
    sb_lines_free(&page->lines);
    sb_map_free(&page->anchors);
    free(page->data);
    sb_arena_free(&page->arena);
    memset(page, 0, sizeof *page);
}
