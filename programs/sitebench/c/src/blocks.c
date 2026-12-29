#include "sb_page.h"

#include <stdlib.h>
#include <string.h>

/* Body parser (m2 section 4). Container content is a fresh array of lines
 * that still point into the page source, so offsets stay file offsets. */

typedef struct {
    sb_page *page;
    sb_diag *diag;
} ctx;

typedef struct {
    sb_block *items;
    size_t count;
    size_t cap;
} block_vec;

typedef struct {
    sb_line *items;
    size_t count;
    size_t cap;
} line_vec;

static void push_line(line_vec *v, size_t start, size_t len) {
    SB_GROW(v->items, v->count, v->cap);
    v->items[v->count].start = start;
    v->items[v->count].len = len;
    v->count++;
}

static sb_block *push_block(block_vec *v, sb_block_kind kind) {
    SB_GROW(v->items, v->count, v->cap);
    sb_block *b = &v->items[v->count++];
    memset(b, 0, sizeof *b);
    b->kind = kind;
    return b;
}

static sb_slice line_at(const ctx *c, sb_line l) { return sb_line_slice(c->page->data, l); }

static size_t fence_of(sb_slice line) {
    size_t n = 0;
    while (n < line.len && line.ptr[n] == '`') n++;
    return n >= 3 ? n : 0;
}

/* Level (0 if none); *text_at is the index of the trimmed text in the line. */
static int heading_of(sb_slice line, size_t *text_at, sb_slice *text) {
    size_t n = 0;
    while (n < line.len && line.ptr[n] == '#') n++;
    if (n < 1 || n > 6 || (n != line.len && !sb_is_ws(line.ptr[n]))) return 0;
    size_t lead = n;
    while (lead < line.len && sb_is_ws(line.ptr[lead])) lead++;
    *text_at = lead;
    *text = sb_trim_ws(sb_slice_of(line.ptr + n, line.len - n));
    return (int)n;
}

static size_t indent_of(sb_slice line) {
    size_t i = 0;
    while (i < line.len && line.ptr[i] == ' ') i++;
    return i;
}

typedef struct {
    size_t indent;
    int ordered;
    unsigned long num;
    size_t content; /* content column C */
} marker;

static int list_marker(sb_slice line, marker *m) {
    size_t i = indent_of(line);
    if (i >= line.len) return 0;
    const char *r = line.ptr + i;
    size_t rlen = line.len - i, mlen;
    unsigned long num = 0;
    int ordered;
    if (r[0] == '-' || r[0] == '*') {
        mlen = 1;
        ordered = 0;
    } else {
        size_t d = 0;
        while (d < rlen && d < 9 && r[d] >= '0' && r[d] <= '9') {
            num = num * 10 + (unsigned long)(r[d] - '0');
            d++;
        }
        if (d == 0 || d >= rlen || r[d] != '.') return 0;
        mlen = d + 1;
        ordered = 1;
    }
    if (rlen > mlen && r[mlen] != ' ') return 0;
    m->indent = i;
    m->ordered = ordered;
    m->num = num;
    m->content = i + mlen + 1;
    return 1;
}

static int is_block_start(sb_slice line) {
    size_t at;
    sb_slice t;
    marker m;
    return fence_of(line) || heading_of(line, &at, &t) || (line.len && line.ptr[0] == '>') || list_marker(line, &m);
}

/* Python bytes.split() whitespace: the code language is the first word. */
static int is_pyspace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }

static void set_inline_single(ctx *c, sb_inline_src *src, size_t off, sb_slice text) {
    sb_arena *a = &c->page->arena;
    src->text = text;
    src->nseg = 1;
    src->seg_start = sb_arena_alloc(a, sizeof(size_t));
    src->seg_off = sb_arena_alloc(a, sizeof(size_t));
    src->seg_start[0] = 0;
    src->seg_off[0] = off;
    sb_parse_inline(src, a);
}

static int parse_blocks(ctx *c, const sb_line *lines, size_t n, int depth, sb_blocks *out);

static int finish(ctx *c, block_vec *v, sb_blocks *out, int rc) {
    if (rc == 0) {
        out->count = v->count;
        out->items = sb_arena_alloc(&c->page->arena, (v->count ? v->count : 1) * sizeof *out->items);
        if (v->count) memcpy(out->items, v->items, v->count * sizeof *out->items);
    }
    free(v->items);
    return rc;
}

static int parse_list(ctx *c, const sb_line *lines, size_t n, size_t *pi, int depth, block_vec *v) {
    size_t i = *pi;
    marker first;
    list_marker(line_at(c, lines[i]), &first);
    sb_block *blk = push_block(v, SB_BLOCK_LIST);
    blk->ordered = first.ordered;
    blk->start = first.num;
    sb_blocks *items = NULL;
    size_t nitems = 0, cap = 0;
    int rc = 0;
    line_vec content = {0};
    for (;;) {
        sb_line ln = lines[i];
        sb_slice line = line_at(c, ln);
        marker m;
        list_marker(line, &m);
        size_t col = m.content;
        content.count = 0;
        push_line(&content, ln.start + col, line.len > col ? line.len - col : 0);
        size_t j = i + 1;
        while (j < n) {
            sb_slice l = line_at(c, lines[j]);
            if (sb_is_blank(l)) {
                size_t k = j;
                while (k < n && sb_is_blank(line_at(c, lines[k]))) k++;
                if (k < n && indent_of(line_at(c, lines[k])) >= col) {
                    for (size_t b = j; b < k; b++) {
                        size_t bl = lines[b].len;
                        push_line(&content, lines[b].start + (col < bl ? col : bl), bl > col ? bl - col : 0);
                    }
                    j = k;
                    continue;
                }
                break;
            }
            if (indent_of(l) >= col) {
                push_line(&content, lines[j].start + col, l.len - col);
                j++;
                continue;
            }
            break;
        }
        SB_GROW(items, nitems, cap);
        memset(&items[nitems], 0, sizeof items[nitems]);
        rc = parse_blocks(c, content.items, content.count, depth + 1, &items[nitems]);
        nitems++;
        if (rc != 0) break;
        size_t k = j;
        while (k < n && sb_is_blank(line_at(c, lines[k]))) k++;
        marker nm;
        if (k < n && list_marker(line_at(c, lines[k]), &nm) && nm.indent == first.indent &&
            nm.ordered == first.ordered) {
            i = k;
            continue;
        }
        i = j;
        break;
    }
    free(content.items);
    /* `blk` is still valid: `v` is not touched while the items are parsed */
    blk->nitems = nitems;
    blk->items = sb_arena_alloc(&c->page->arena, (nitems ? nitems : 1) * sizeof *items);
    if (nitems) memcpy(blk->items, items, nitems * sizeof *items);
    free(items);
    *pi = i;
    return rc;
}

static int parse_blocks(ctx *c, const sb_line *lines, size_t n, int depth, sb_blocks *out) {
    block_vec v = {0};
    sb_arena *a = &c->page->arena;
    const char *path = c->page->path;
    size_t i = 0;
    while (i < n) {
        sb_line ln = lines[i];
        sb_slice line = line_at(c, ln);
        if (sb_is_blank(line)) {
            i++;
            continue;
        }
        size_t ft = fence_of(line);
        if (ft) {
            size_t j = i + 1;
            for (; j < n; j++) {
                sb_slice cl = line_at(c, lines[j]);
                while (cl.len && sb_is_ws(cl.ptr[cl.len - 1])) cl.len--;
                size_t bt = 0;
                while (bt < cl.len && cl.ptr[bt] == '`') bt++;
                if (cl.len >= ft && bt == cl.len) break;
            }
            if (j >= n) return finish(c, &v, out, sb_diag_set(c->diag, SB_ERR_UNCLOSED_FENCE, path, ln.start));
            sb_block *b = push_block(&v, SB_BLOCK_CODE);
            sb_slice info = sb_trim_ws(sb_slice_of(line.ptr + ft, line.len - ft));
            size_t s = 0;
            while (s < info.len && is_pyspace(info.ptr[s])) s++;
            size_t e = s;
            while (e < info.len && !is_pyspace(info.ptr[e])) e++;
            b->lang = sb_slice_of(info.ptr + s, e - s);
            b->ncode = j - i - 1;
            b->code = sb_arena_alloc(a, (b->ncode ? b->ncode : 1) * sizeof *b->code);
            for (size_t k = 0; k < b->ncode; k++) b->code[k] = line_at(c, lines[i + 1 + k]);
            i = j + 1;
            continue;
        }
        size_t text_at;
        sb_slice htext;
        int level = heading_of(line, &text_at, &htext);
        if (level) {
            sb_block *b = push_block(&v, SB_BLOCK_HEADING);
            b->level = level;
            set_inline_single(c, &b->inl, ln.start + text_at, htext);
            i++;
            continue;
        }
        if (line.ptr[0] == '>') {
            if (depth + 1 > SB_MAX_DEPTH)
                return finish(c, &v, out, sb_diag_set(c->diag, SB_ERR_TOO_DEEP, path, ln.start));
            line_vec sub = {0};
            size_t j = i;
            while (j < n && lines[j].len > 0 && c->page->data[lines[j].start] == '>') {
                size_t cut = (lines[j].len > 1 && c->page->data[lines[j].start + 1] == ' ') ? 2 : 1;
                push_line(&sub, lines[j].start + cut, lines[j].len - cut);
                j++;
            }
            sb_blocks children = {0};
            int rc = parse_blocks(c, sub.items, sub.count, depth + 1, &children);
            free(sub.items);
            if (rc != 0) return finish(c, &v, out, rc);
            push_block(&v, SB_BLOCK_QUOTE)->children = children;
            i = j;
            continue;
        }
        marker m;
        if (list_marker(line, &m)) {
            if (depth + 1 > SB_MAX_DEPTH)
                return finish(c, &v, out, sb_diag_set(c->diag, SB_ERR_TOO_DEEP, path, ln.start));
            if (parse_list(c, lines, n, &i, depth, &v) != 0) return finish(c, &v, out, -1);
            continue;
        }
        /* paragraph */
        size_t j = i;
        while (j < n) {
            sb_slice l = line_at(c, lines[j]);
            if (sb_is_blank(l) || (j > i && is_block_start(l))) break;
            j++;
        }
        sb_block *b = push_block(&v, SB_BLOCK_PARAGRAPH);
        size_t nseg = j - i;
        sb_inline_src *src = &b->inl;
        if (nseg == 1) {
            sb_slice t = sb_trim_ws(line);
            set_inline_single(c, src, ln.start + (size_t)(t.ptr - line.ptr), t);
        } else {
            src->nseg = nseg;
            src->seg_start = sb_arena_alloc(a, nseg * sizeof(size_t));
            src->seg_off = sb_arena_alloc(a, nseg * sizeof(size_t));
            size_t total = 0;
            for (size_t k = 0; k < nseg; k++) total += sb_trim_ws(line_at(c, lines[i + k])).len + 1;
            char *text = sb_arena_alloc(a, total);
            size_t pos = 0;
            for (size_t k = 0; k < nseg; k++) {
                sb_slice l = line_at(c, lines[i + k]);
                sb_slice t = sb_trim_ws(l);
                if (k > 0) text[pos++] = '\n';
                src->seg_start[k] = pos;
                src->seg_off[k] = lines[i + k].start + (size_t)(t.ptr - l.ptr);
                if (t.len) memcpy(text + pos, t.ptr, t.len);
                pos += t.len;
            }
            src->text = sb_slice_of(text, pos);
            sb_parse_inline(src, a);
        }
        i = j;
    }
    return finish(c, &v, out, 0);
}

int sb_parse_body(sb_page *page, size_t first_line, sb_diag *diag) {
    ctx c;
    c.page = page;
    c.diag = diag;
    size_t n = page->lines.count > first_line ? page->lines.count - first_line : 0;
    return parse_blocks(&c, page->lines.items + first_line, n, 0, &page->blocks);
}
