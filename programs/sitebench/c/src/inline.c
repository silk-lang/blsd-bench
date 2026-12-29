#include "sb_page.h"

#include <stdlib.h>
#include <string.h>

/* Inline syntax (m2 section 5): a token pass, then emphasis matching. */

typedef enum { TK_TEXT, TK_CODE, TK_XREF, TK_LINK, TK_STAR } tok_kind;

typedef struct tok tok;

typedef struct {
    tok *items;
    size_t count;
    size_t cap;
} tok_vec;

struct tok {
    tok_kind kind;
    sb_slice s; /* TEXT (arena), CODE, XREF target, LINK destination */
    size_t pos; /* XREF, LINK */
    tok_vec label;
    int size, can_open, can_close; /* STAR */
};

static int is_punct(unsigned char c) {
    return (c >= 33 && c <= 47) || (c >= 58 && c <= 64) || (c >= 91 && c <= 96) || (c >= 123 && c <= 126);
}

static int is_inline_ws(char c) { return c == ' ' || c == '\t' || c == '\n'; }

static tok *push_tok(tok_vec *v, tok_kind kind) {
    SB_GROW(v->items, v->count, v->cap);
    tok *t = &v->items[v->count++];
    memset(t, 0, sizeof *t);
    t->kind = kind;
    return t;
}

static void flush(tok_vec *v, sb_buf *buf, sb_arena *a) {
    if (buf->len == 0) return;
    push_tok(v, TK_TEXT)->s = sb_arena_slice(a, sb_buf_view(buf));
    sb_buf_clear(buf);
}

/* First index of `cc` in [from, end), or end. */
static size_t find_pair(const char *t, size_t from, size_t end, char c) {
    for (size_t i = from; i + 1 < end; i++)
        if (t[i] == c && t[i + 1] == c) return i;
    return end;
}

static void tokenize(const char *t, size_t start, size_t end, int allow_links, tok_vec *out, sb_buf *buf,
                     sb_arena *a) {
    size_t i = start;
    while (i < end) {
        char c = t[i];
        if (c == '\\' && i + 1 < end && is_punct((unsigned char)t[i + 1])) {
            sb_buf_byte(buf, t[i + 1]);
            i += 2;
        } else if (c == '`') {
            size_t n = 1;
            while (i + n < end && t[i + n] == '`') n++;
            size_t j = i + n, found = end;
            while (j < end) {
                if (t[j] == '`') {
                    size_t m = 1;
                    while (j + m < end && t[j + m] == '`') m++;
                    if (m == n) {
                        found = j;
                        break;
                    }
                    j += m;
                } else {
                    j++;
                }
            }
            if (found < end) {
                flush(out, buf, a);
                push_tok(out, TK_CODE)->s = sb_slice_of(t + i + n, found - i - n);
                i = found + n;
            } else {
                sb_buf_push(buf, t + i, n);
                i += n;
            }
        } else if (c == '[' && allow_links) {
            if (i + 1 < end && t[i + 1] == '[') {
                size_t j = find_pair(t, i + 2, end, ']');
                if (j < end) {
                    int ok = j > i + 2;
                    for (size_t k = i + 2; k < j && ok; k++)
                        if (t[k] == ' ' || t[k] == '\t' || t[k] == '\n' || t[k] == ']') ok = 0;
                    if (ok) {
                        flush(out, buf, a);
                        tok *x = push_tok(out, TK_XREF);
                        x->s = sb_slice_of(t + i + 2, j - i - 2);
                        x->pos = i;
                        i = j + 2;
                        continue;
                    }
                }
            }
            size_t k = i + 1;
            int ok = 0;
            while (k < end) {
                char ch = t[k];
                if (ch == '\\' && k + 1 < end) {
                    k += 2;
                    continue;
                }
                if (ch == '[') break;
                if (ch == ']') {
                    ok = 1;
                    break;
                }
                k++;
            }
            if (ok && k + 1 < end && t[k + 1] == '(') {
                const char *close = memchr(t + k + 2, ')', end - (k + 2));
                if (close) {
                    size_t m = (size_t)(close - t);
                    int good = m > k + 2;
                    for (size_t q = k + 2; q < m && good; q++)
                        if (t[q] == ' ' || t[q] == '\t' || t[q] == '\n' || t[q] == '(') good = 0;
                    if (good) {
                        flush(out, buf, a);
                        tok_vec label = {0};
                        tokenize(t, i + 1, k, 0, &label, buf, a);
                        tok *l = push_tok(out, TK_LINK);
                        l->s = sb_slice_of(t + k + 2, m - k - 2);
                        l->pos = i;
                        l->label = label;
                        i = m + 1;
                        continue;
                    }
                }
            }
            sb_buf_byte(buf, c);
            i++;
        } else if (c == '*') {
            size_t n = 1;
            while (i + n < end && t[i + n] == '*') n++;
            flush(out, buf, a);
            size_t p = i;
            size_t count = n / 2 + (n % 2);
            for (size_t d = 0; d < count; d++) {
                int s = d < n / 2 ? 2 : 1;
                tok *st = push_tok(out, TK_STAR);
                st->size = s;
                st->can_open = p + (size_t)s < end && !is_inline_ws(t[p + (size_t)s]);
                st->can_close = p > start && !is_inline_ws(t[p - 1]);
                p += (size_t)s;
            }
            i += n;
        } else {
            sb_buf_byte(buf, c);
            i++;
        }
    }
    flush(out, buf, a);
}

typedef struct {
    sb_inline *items;
    size_t count;
    size_t cap;
} node_vec;

static sb_inline *push_node(node_vec *v, sb_inline_kind kind) {
    SB_GROW(v->items, v->count, v->cap);
    sb_inline *n = &v->items[v->count++];
    memset(n, 0, sizeof *n);
    n->kind = kind;
    return n;
}

static void build_tokens(const tok_vec *toks, sb_arena *a, sb_inline **nodes_out, size_t *n_out);

/* next[s-1][i]: smallest j >= i whose token is a star of size s that can
 * close (toks->count when none). */
static void build_range(const tok_vec *toks, size_t lo, size_t hi, size_t *const next[2], sb_arena *a,
                        sb_inline **nodes_out, size_t *n_out) {
    node_vec v = {0};
    size_t i = lo;
    while (i < hi) {
        const tok *t = &toks->items[i];
        switch (t->kind) {
        case TK_STAR: {
            if (t->can_open && i + 2 <= hi) {
                size_t j = next[t->size - 1][i + 2];
                if (j < hi) {
                    sb_inline *kids;
                    size_t nk;
                    build_range(toks, i + 1, j, next, a, &kids, &nk);
                    sb_inline *n = push_node(&v, t->size == 2 ? SB_IN_STRONG : SB_IN_EM);
                    n->kids = kids;
                    n->nkids = nk;
                    i = j + 1;
                    continue;
                }
            }
            push_node(&v, SB_IN_TEXT)->s = t->size == 2 ? sb_cstr("**") : sb_cstr("*");
            break;
        }
        case TK_TEXT: push_node(&v, SB_IN_TEXT)->s = t->s; break;
        case TK_CODE: push_node(&v, SB_IN_CODE)->s = t->s; break;
        case TK_XREF: {
            sb_inline *n = push_node(&v, SB_IN_XREF);
            n->s = t->s;
            n->pos = t->pos;
            break;
        }
        case TK_LINK: {
            sb_inline *kids;
            size_t nk;
            build_tokens(&t->label, a, &kids, &nk);
            sb_inline *n = push_node(&v, SB_IN_LINK);
            n->s = t->s;
            n->pos = t->pos;
            n->kids = kids;
            n->nkids = nk;
            break;
        }
        }
        i++;
    }
    *n_out = v.count;
    *nodes_out = sb_arena_alloc(a, (v.count ? v.count : 1) * sizeof(sb_inline));
    if (v.count) memcpy(*nodes_out, v.items, v.count * sizeof(sb_inline));
    free(v.items);
}

static void build_tokens(const tok_vec *toks, sb_arena *a, sb_inline **nodes_out, size_t *n_out) {
    size_t n = toks->count;
    size_t *next[2];
    next[0] = sb_xmalloc((n + 2) * sizeof(size_t));
    next[1] = sb_xmalloc((n + 2) * sizeof(size_t));
    next[0][n] = next[0][n + 1] = n;
    next[1][n] = next[1][n + 1] = n;
    for (size_t k = n; k-- > 0;) {
        const tok *t = &toks->items[k];
        int closer = t->kind == TK_STAR && t->can_close;
        next[0][k] = closer && t->size == 1 ? k : next[0][k + 1];
        next[1][k] = closer && t->size == 2 ? k : next[1][k + 1];
    }
    build_range(toks, 0, n, next, a, nodes_out, n_out);
    free(next[0]);
    free(next[1]);
}

static void free_toks(tok_vec *v) {
    for (size_t i = 0; i < v->count; i++)
        if (v->items[i].kind == TK_LINK) free_toks(&v->items[i].label);
    free(v->items);
}

void sb_parse_inline(sb_inline_src *src, sb_arena *a) {
    tok_vec toks = {0};
    sb_buf buf = {0};
    tokenize(src->text.ptr, 0, src->text.len, 1, &toks, &buf, a);
    build_tokens(&toks, a, &src->nodes, &src->nnodes);
    free_toks(&toks);
    sb_buf_free(&buf);
}

size_t sb_inline_offset(const sb_inline_src *src, size_t pos) {
    size_t lo = 0, hi = src->nseg; /* last k with seg_start[k] <= pos */
    while (hi - lo > 1) {
        size_t mid = lo + (hi - lo) / 2;
        if (src->seg_start[mid] <= pos) lo = mid;
        else hi = mid;
    }
    return src->seg_off[lo] + (pos - src->seg_start[lo]);
}

void sb_plain_text(sb_buf *out, const sb_inline *nodes, size_t n) {
    for (size_t i = 0; i < n; i++) {
        const sb_inline *nd = &nodes[i];
        switch (nd->kind) {
        case SB_IN_TEXT:
        case SB_IN_CODE:
        case SB_IN_XREF: sb_buf_slice(out, nd->s); break;
        case SB_IN_EM:
        case SB_IN_STRONG:
        case SB_IN_LINK: sb_plain_text(out, nd->kids, nd->nkids); break;
        }
    }
}

void sb_search_text(sb_buf *out, const sb_inline *nodes, size_t n) {
    for (size_t i = 0; i < n; i++) {
        const sb_inline *nd = &nodes[i];
        switch (nd->kind) {
        case SB_IN_TEXT: sb_buf_slice(out, nd->s); break;
        case SB_IN_CODE:
        case SB_IN_XREF: sb_buf_byte(out, ' '); break;
        case SB_IN_EM:
        case SB_IN_STRONG:
        case SB_IN_LINK: sb_search_text(out, nd->kids, nd->nkids); break;
        }
    }
}
