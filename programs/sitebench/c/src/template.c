#include "sb_template.h"
#include "sb_render.h"

#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- fields */

enum { T_NONE, T_STR, T_FRAG, T_TAGS, T_NAV_ITEMS };

static const char *const FIELD_NAMES[SB_F_COUNT] = {
    "site_title", "base_url", "root", "url", "title", "weight", "body", "toc", "tags", "name", "depth", "pages",
};

/* TYPES[scope][field] */
static const unsigned char TYPES[SB_SCOPE_COUNT][SB_F_COUNT + 1] = {
    /* page */
    {T_STR, T_STR, T_STR, T_STR, T_STR, T_STR, T_FRAG, T_FRAG, T_TAGS, T_NONE, T_NONE, T_NONE, T_NONE},
    /* nav */
    {T_STR, T_STR, T_STR, T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_NAV_ITEMS, T_NONE},
    /* tag */
    {T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_NONE, T_STR, T_NONE, T_NONE, T_NONE},
    /* navigation item */
    {T_NONE, T_NONE, T_NONE, T_STR, T_STR, T_STR, T_NONE, T_NONE, T_TAGS, T_NONE, T_STR, T_NONE, T_NONE},
};

static sb_field field_of(sb_slice name) {
    for (int f = 0; f < SB_F_COUNT; f++)
        if (sb_slice_eq(name, FIELD_NAMES[f])) return (sb_field)f;
    return SB_F_UNKNOWN;
}

/* ---------------------------------------------------------------- parse */

static int is_ident(sb_slice s) {
    if (s.len == 0) return 0;
    for (size_t i = 0; i < s.len; i++) {
        char c = s.ptr[i];
        int ok = (c >= 'a' && c <= 'z') || c == '_' || (i > 0 && c >= '0' && c <= '9');
        if (!ok) return 0;
    }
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

/* Index of the first `cc` pair at or after `from`, or len. */
static size_t find_pair(const char *d, size_t from, size_t len, char c) {
    size_t i = from;
    while (i + 1 < len) {
        const char *q = memchr(d + i, c, len - i - 1);
        if (!q) return len;
        i = (size_t)(q - d);
        if (d[i + 1] == c) return i;
        i++;
    }
    return len;
}

static sb_tnode *push_node(sb_tnodes *v, sb_tnode_kind kind, size_t off) {
    SB_GROW(v->items, v->count, v->cap);
    sb_tnode *n = &v->items[v->count++];
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->off = off;
    return n;
}

typedef struct {
    sb_tnode *node;
    int in_else;
} open_block;

int sb_template_parse(sb_template *t, char *source, size_t len, sb_diag *diag) {
    t->source = source;
    t->source_len = len;
    const char *d = source;
    open_block *stack = NULL;
    size_t depth = 0, cap = 0;
    sb_tnodes *cur = &t->nodes;
    size_t pos = 0;
    int rc = 0;
    for (;;) {
        size_t i = find_pair(d, pos, len, '{');
        if (i >= len) break;
        size_t k = find_pair(d, i + 2, len, '}');
        if (k >= len) {
            rc = sb_diag_set(diag, SB_ERR_TEMPLATE, t->path, i);
            goto done;
        }
        sb_slice s = trim_spaces(sb_slice_of(d + i + 2, k - i - 2));
        if (pos < i) push_node(cur, SB_TN_LIT, pos)->text = sb_slice_of(d + pos, i - pos);
        if (sb_slice_eq(s, "else")) {
            if (depth == 0 || stack[depth - 1].node->kind != SB_TN_IF || stack[depth - 1].in_else) {
                rc = sb_diag_set(diag, SB_ERR_TEMPLATE, t->path, i);
                goto done;
            }
            stack[depth - 1].in_else = 1;
            cur = &stack[depth - 1].node->alt;
        } else if (sb_slice_eq(s, "/if") || sb_slice_eq(s, "/each")) {
            sb_tnode_kind want = sb_slice_eq(s, "/if") ? SB_TN_IF : SB_TN_EACH;
            if (depth == 0 || stack[depth - 1].node->kind != want) {
                rc = sb_diag_set(diag, SB_ERR_TEMPLATE, t->path, i);
                goto done;
            }
            depth--;
            if (depth == 0) cur = &t->nodes;
            else cur = stack[depth - 1].in_else ? &stack[depth - 1].node->alt : &stack[depth - 1].node->body;
        } else if (sb_slice_starts(s, "#if ") || sb_slice_starts(s, "#each ")) {
            int is_if = sb_slice_starts(s, "#if ");
            size_t kw = is_if ? 4 : 6;
            sb_slice name = trim_spaces(sb_slice_of(s.ptr + kw, s.len - kw));
            if (!is_ident(name)) {
                rc = sb_diag_set(diag, SB_ERR_TEMPLATE, t->path, i);
                goto done;
            }
            sb_tnode *n = push_node(cur, is_if ? SB_TN_IF : SB_TN_EACH, i);
            n->field = field_of(name);
            SB_GROW(stack, depth, cap);
            stack[depth].node = n;
            stack[depth].in_else = 0;
            depth++;
            cur = &n->body;
        } else if (s.len > 0 && s.ptr[0] == '>') {
            sb_slice name = trim_spaces(sb_slice_of(s.ptr + 1, s.len - 1));
            if (!sb_is_name(name)) {
                rc = sb_diag_set(diag, SB_ERR_TEMPLATE, t->path, i);
                goto done;
            }
            push_node(cur, SB_TN_PARTIAL, i)->text = name;
        } else if (is_ident(s)) {
            push_node(cur, SB_TN_VAR, i)->field = field_of(s);
        } else {
            rc = sb_diag_set(diag, SB_ERR_TEMPLATE, t->path, i);
            goto done;
        }
        pos = k + 2;
    }
    if (depth > 0) {
        rc = sb_diag_set(diag, SB_ERR_TEMPLATE, t->path, stack[depth - 1].node->off);
        goto done;
    }
    if (pos < len) push_node(cur, SB_TN_LIT, pos)->text = sb_slice_of(d + pos, len - pos);
done:
    free(stack);
    return rc;
}

/* ---------------------------------------------------------------- registry */

void sb_templates_add(sb_templates *ts, sb_template *t) {
    SB_GROW(ts->items, ts->count, ts->cap);
    ts->items[ts->count++] = t;
    sb_map_put(&ts->by_name, sb_cstr(t->name), NULL)->ptr = t;
}

const sb_template *sb_templates_find(const sb_templates *ts, sb_slice name) {
    sb_map_slot *s = sb_map_get(&ts->by_name, name);
    return s ? s->ptr : NULL;
}

static void free_nodes(sb_tnodes *v) {
    for (size_t i = 0; i < v->count; i++) {
        free_nodes(&v->items[i].body);
        free_nodes(&v->items[i].alt);
    }
    free(v->items);
}

void sb_templates_free(sb_templates *ts) {
    for (size_t i = 0; i < ts->count; i++) {
        sb_template *t = ts->items[i];
        free_nodes(&t->nodes);
        free(t->name);
        free(t->path);
        free(t->source);
        free(t);
    }
    free(ts->items);
    sb_map_free(&ts->by_name);
    memset(ts, 0, sizeof *ts);
}

/* ---------------------------------------------------------------- check */

static int type_of(const sb_scope *s, sb_field f) {
    for (; s; s = s->outer)
        if (TYPES[s->kind][f] != T_NONE) return TYPES[s->kind][f];
    return T_NONE;
}

typedef struct chain {
    const sb_template *t;
    const struct chain *prev;
} chain;

static int check_nodes(const sb_templates *ts, const sb_template *tpl, sb_tnodes *nodes, const sb_scope *scope,
                       const chain *incl, sb_diag *diag) {
    for (size_t i = 0; i < nodes->count; i++) {
        sb_tnode *n = &nodes->items[i];
        int ty;
        switch (n->kind) {
        case SB_TN_LIT: break;
        case SB_TN_VAR:
            ty = type_of(scope, n->field);
            if (ty == T_NONE || ty == T_TAGS || ty == T_NAV_ITEMS)
                return sb_diag_set(diag, SB_ERR_TEMPLATE, tpl->path, n->off);
            break;
        case SB_TN_IF:
            if (type_of(scope, n->field) == T_NONE) return sb_diag_set(diag, SB_ERR_TEMPLATE, tpl->path, n->off);
            if (check_nodes(ts, tpl, &n->body, scope, incl, diag) != 0) return -1;
            if (check_nodes(ts, tpl, &n->alt, scope, incl, diag) != 0) return -1;
            break;
        case SB_TN_EACH: {
            ty = type_of(scope, n->field);
            if (ty != T_TAGS && ty != T_NAV_ITEMS) return sb_diag_set(diag, SB_ERR_TEMPLATE, tpl->path, n->off);
            sb_scope inner;
            inner.kind = ty == T_TAGS ? SB_SCOPE_TAG : SB_SCOPE_NAV_ITEM;
            inner.data = NULL;
            inner.outer = scope;
            if (check_nodes(ts, tpl, &n->body, &inner, incl, diag) != 0) return -1;
            break;
        }
        case SB_TN_PARTIAL: {
            sb_map_slot *slot = sb_map_get(&ts->by_name, n->text);
            sb_template *sub = slot ? slot->ptr : NULL;
            if (!sub) return sb_diag_set(diag, SB_ERR_TEMPLATE, tpl->path, n->off);
            for (const chain *c = incl; c; c = c->prev)
                if (c->t == sub) return sb_diag_set(diag, SB_ERR_TEMPLATE_CYCLE, tpl->path, n->off);
            n->partial = sub;
            chain next;
            next.t = sub;
            next.prev = incl;
            if (check_nodes(ts, sub, &sub->nodes, scope, &next, diag) != 0) return -1;
            break;
        }
        }
    }
    return 0;
}

static int cmp_by_name(const void *a, const void *b) {
    return strcmp((*(sb_template *const *)a)->name, (*(sb_template *const *)b)->name);
}

int sb_templates_check(sb_templates *ts, sb_diag *diag) {
    sb_template **sorted = sb_xmalloc((ts->count ? ts->count : 1) * sizeof *sorted);
    if (ts->count) memcpy(sorted, ts->items, ts->count * sizeof *sorted);
    qsort(sorted, ts->count, sizeof *sorted, cmp_by_name);
    int rc = 0;
    for (size_t i = 0; i < ts->count && rc == 0; i++) {
        sb_template *t = sorted[i];
        if (t->name[0] == '_') continue;
        sb_scope scope;
        scope.kind = strcmp(t->name, "nav") == 0 ? SB_SCOPE_NAV : SB_SCOPE_PAGE;
        scope.data = NULL;
        scope.outer = NULL;
        chain c;
        c.t = t;
        c.prev = NULL;
        rc = check_nodes(ts, t, &t->nodes, &scope, &c, diag);
    }
    free(sorted);
    return rc;
}

/* ---------------------------------------------------------------- render */

typedef struct {
    int type;
    sb_slice str;
    const void *list;
    size_t n;
} value;

static value lookup(const sb_scope *s, sb_field f) {
    value v;
    memset(&v, 0, sizeof v);
    for (; s; s = s->outer) {
        int ty = TYPES[s->kind][f];
        if (ty == T_NONE) continue;
        v.type = ty;
        switch (s->kind) {
        case SB_SCOPE_PAGE: {
            const sb_page_scope *p = s->data;
            switch (f) {
            case SB_F_SITE_TITLE: v.str = p->site_title; break;
            case SB_F_BASE_URL: v.str = p->base_url; break;
            case SB_F_ROOT: v.str = p->root; break;
            case SB_F_URL: v.str = p->url; break;
            case SB_F_TITLE: v.str = p->title; break;
            case SB_F_WEIGHT: v.str = p->weight; break;
            case SB_F_BODY: v.str = p->body; break;
            case SB_F_TOC: v.str = p->toc; break;
            case SB_F_TAGS: v.list = p->tags; v.n = p->ntags; break;
            default: break;
            }
            break;
        }
        case SB_SCOPE_NAV: {
            const sb_nav_scope *p = s->data;
            switch (f) {
            case SB_F_SITE_TITLE: v.str = p->site_title; break;
            case SB_F_BASE_URL: v.str = p->base_url; break;
            case SB_F_ROOT: v.str = p->root; break;
            case SB_F_PAGES: v.list = p->items; v.n = p->nitems; break;
            default: break;
            }
            break;
        }
        case SB_SCOPE_TAG: v.str = *(const sb_slice *)s->data; break;
        case SB_SCOPE_NAV_ITEM: {
            const sb_nav_item *p = s->data;
            switch (f) {
            case SB_F_TITLE: v.str = p->title; break;
            case SB_F_URL: v.str = p->url; break;
            case SB_F_DEPTH: v.str = p->depth; break;
            case SB_F_WEIGHT: v.str = p->weight; break;
            case SB_F_TAGS: v.list = p->tags; v.n = p->ntags; break;
            default: break;
            }
            break;
        }
        case SB_SCOPE_COUNT: break;
        }
        return v;
    }
    return v;
}

static void render_nodes(const sb_tnodes *nodes, const sb_scope *scope, sb_buf *out) {
    for (size_t i = 0; i < nodes->count; i++) {
        const sb_tnode *n = &nodes->items[i];
        switch (n->kind) {
        case SB_TN_LIT: sb_buf_slice(out, n->text); break;
        case SB_TN_VAR: {
            value v = lookup(scope, n->field);
            if (v.type == T_FRAG) sb_buf_slice(out, v.str);
            else sb_escape_text(out, v.str);
            break;
        }
        case SB_TN_IF: {
            value v = lookup(scope, n->field);
            int truthy = (v.type == T_TAGS || v.type == T_NAV_ITEMS) ? v.n > 0 : v.str.len > 0;
            render_nodes(truthy ? &n->body : &n->alt, scope, out);
            break;
        }
        case SB_TN_EACH: {
            value v = lookup(scope, n->field);
            sb_scope inner;
            inner.outer = scope;
            for (size_t k = 0; k < v.n; k++) {
                if (v.type == T_TAGS) {
                    inner.kind = SB_SCOPE_TAG;
                    inner.data = (const sb_slice *)v.list + k;
                } else {
                    inner.kind = SB_SCOPE_NAV_ITEM;
                    inner.data = (const sb_nav_item *)v.list + k;
                }
                render_nodes(&n->body, &inner, out);
            }
            break;
        }
        case SB_TN_PARTIAL: render_nodes(&n->partial->nodes, scope, out); break;
        }
    }
}

void sb_template_render(const sb_template *t, const sb_scope *scope, sb_buf *out) {
    render_nodes(&t->nodes, scope, out);
}

/* ---------------------------------------------------------------- closure */

/* Does any template reachable from `nodes` through partials (in any branch
 * or loop) have `changed` set? Templates already marked with `gen` are skipped. */
static int nodes_reach_changed(sb_templates *ts, const sb_tnodes *nodes, unsigned gen);

static int template_reaches_changed(sb_templates *ts, sb_template *t, unsigned gen) {
    if (t->visit == gen) return 0;
    t->visit = gen;
    return t->changed || nodes_reach_changed(ts, &t->nodes, gen);
}

static int nodes_reach_changed(sb_templates *ts, const sb_tnodes *nodes, unsigned gen) {
    for (size_t i = 0; i < nodes->count; i++) {
        const sb_tnode *n = &nodes->items[i];
        if (n->kind == SB_TN_PARTIAL) {
            sb_map_slot *s = sb_map_get(&ts->by_name, n->text);
            if (s && template_reaches_changed(ts, s->ptr, gen)) return 1;
        } else if (n->kind == SB_TN_IF || n->kind == SB_TN_EACH) {
            if (nodes_reach_changed(ts, &n->body, gen) || nodes_reach_changed(ts, &n->alt, gen)) return 1;
        }
    }
    return 0;
}

void sb_templates_closure(sb_templates *ts) {
    for (size_t i = 0; i < ts->count; i++) ts->items[i]->visit = 0;
    for (size_t i = 0; i < ts->count; i++)
        ts->items[i]->closure_changed = template_reaches_changed(ts, ts->items[i], (unsigned)i + 1);
}
