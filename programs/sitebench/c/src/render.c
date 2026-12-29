#include "sb_render.h"

/* Rendering target: HTML bytes plus the cross-reference label slots. */
typedef struct {
    sb_buf *out;
    sb_slots *slots;
} emitter;


static void render_inline(emitter *em, const sb_inline *nodes, size_t n) {
    sb_buf *out = em->out;
    for (size_t i = 0; i < n; i++) {
        const sb_inline *nd = &nodes[i];
        switch (nd->kind) {
        case SB_IN_TEXT: sb_escape_text(out, nd->s); break;
        case SB_IN_CODE:
            sb_buf_str(out, "<code>");
            sb_escape_text(out, nd->s);
            sb_buf_str(out, "</code>");
            break;
        case SB_IN_EM:
            sb_buf_str(out, "<em>");
            render_inline(em, nd->kids, nd->nkids);
            sb_buf_str(out, "</em>");
            break;
        case SB_IN_STRONG:
            sb_buf_str(out, "<strong>");
            render_inline(em, nd->kids, nd->nkids);
            sb_buf_str(out, "</strong>");
            break;
        case SB_IN_LINK:
            sb_buf_str(out, "<a href=\"");
            sb_escape_text(out, nd->href);
            sb_buf_str(out, "\">");
            render_inline(em, nd->kids, nd->nkids);
            sb_buf_str(out, "</a>");
            break;
        case SB_IN_XREF:
            sb_buf_str(out, "<a href=\"");
            sb_escape_text(out, nd->href);
            sb_buf_str(out, "\">");
            SB_GROW(em->slots->items, em->slots->count, em->slots->cap);
            em->slots->items[em->slots->count].at = out->len;
            em->slots->items[em->slots->count].target = nd->label;
            em->slots->count++;
            sb_buf_str(out, "</a>");
            break;
        }
    }
}

static void render_block(emitter *em, const sb_block *b);
static void render_blocks(emitter *em, const sb_blocks *blocks);

static void render_list(emitter *em, const sb_block *b) {
    sb_buf *out = em->out;
    if (!b->ordered) sb_buf_str(out, "<ul>");
    else if (b->start == 1) sb_buf_str(out, "<ol>");
    else {
        sb_buf_str(out, "<ol start=\"");
        sb_buf_uint(out, b->start);
        sb_buf_str(out, "\">");
    }
    sb_buf_byte(out, '\n');
    for (size_t i = 0; i < b->nitems; i++) {
        const sb_blocks *item = &b->items[i];
        if (i > 0) sb_buf_byte(out, '\n');
        sb_buf_str(out, "<li>");
        for (size_t k = 0; k < item->count; k++) {
            const sb_block *child = &item->items[k];
            if (k > 0) sb_buf_byte(out, '\n');
            if (k == 0 && child->kind == SB_BLOCK_PARAGRAPH) render_inline(em, child->inl.nodes, child->inl.nnodes);
            else render_block(em, child);
        }
        sb_buf_str(out, "</li>");
    }
    sb_buf_byte(out, '\n');
    sb_buf_str(out, b->ordered ? "</ol>" : "</ul>");
}

static void render_block(emitter *em, const sb_block *b) {
    sb_buf *out = em->out;
    switch (b->kind) {
    case SB_BLOCK_HEADING: {
        char lv = (char)('0' + b->level);
        sb_buf_str(out, "<h");
        sb_buf_byte(out, lv);
        sb_buf_str(out, " id=\"");
        sb_buf_slice(out, b->slug);
        sb_buf_str(out, "\">");
        render_inline(em, b->inl.nodes, b->inl.nnodes);
        sb_buf_str(out, "</h");
        sb_buf_byte(out, lv);
        sb_buf_byte(out, '>');
        break;
    }
    case SB_BLOCK_PARAGRAPH:
        sb_buf_str(out, "<p>");
        render_inline(em, b->inl.nodes, b->inl.nnodes);
        sb_buf_str(out, "</p>");
        break;
    case SB_BLOCK_CODE:
        sb_buf_str(out, "<pre><code");
        if (b->lang.len) {
            sb_buf_str(out, " class=\"language-");
            sb_escape_text(out, b->lang);
            sb_buf_byte(out, '"');
        }
        sb_buf_byte(out, '>');
        for (size_t i = 0; i < b->ncode; i++) {
            sb_escape_text(out, b->code[i]);
            sb_buf_byte(out, '\n');
        }
        sb_buf_str(out, "</code></pre>");
        break;
    case SB_BLOCK_QUOTE:
        if (b->children.count == 0) {
            sb_buf_str(out, "<blockquote></blockquote>");
            break;
        }
        sb_buf_str(out, "<blockquote>\n");
        render_blocks(em, &b->children);
        sb_buf_str(out, "\n</blockquote>");
        break;
    case SB_BLOCK_LIST: render_list(em, b); break;
    }
}

static void render_blocks(emitter *em, const sb_blocks *blocks) {
    for (size_t i = 0; i < blocks->count; i++) {
        if (i > 0) sb_buf_byte(em->out, '\n');
        render_block(em, &blocks->items[i]);
    }
}

void sb_render_blocks(sb_buf *out, sb_slots *slots, const sb_blocks *blocks) {
    emitter em;
    em.out = out;
    em.slots = slots;
    render_blocks(&em, blocks);
}

void sb_render_toc(sb_buf *out, const sb_page *page) {
    if (page->ntoc == 0) return;
    sb_buf_str(out, "<ul class=\"toc\">\n");
    for (size_t i = 0; i < page->ntoc; i++) {
        const sb_toc_entry *e = &page->toc[i];
        sb_buf_str(out, "<li class=\"toc-");
        sb_buf_byte(out, (char)('0' + e->level));
        sb_buf_str(out, "\"><a href=\"#");
        sb_buf_slice(out, e->slug);
        sb_buf_str(out, "\">");
        sb_escape_text(out, e->plain);
        sb_buf_str(out, "</a></li>\n");
    }
    sb_buf_str(out, "</ul>");
}
