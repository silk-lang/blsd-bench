#include "sb_page.h"
#include "sb_render.h"

#include <stdlib.h>
#include <string.h>

/* Per-page facts derived once from the block tree: anchors (unique slugs),
 * table of contents, outbound links with offsets and term counts. */

typedef struct {
    sb_page *page;
    sb_buf tmp, slug;
    sb_toc_entry *toc;
    size_t ntoc, toc_cap;
    sb_link_ref *links;
    size_t nlinks, links_cap;
    sb_map terms;
    sb_buf words;
} facts;

static void collect_links(facts *f, const sb_inline_src *src, sb_inline *nodes, size_t n) {
    for (size_t i = 0; i < n; i++) {
        sb_inline *nd = &nodes[i];
        if (nd->kind == SB_IN_LINK || nd->kind == SB_IN_XREF) {
            SB_GROW(f->links, f->nlinks, f->links_cap);
            f->links[f->nlinks].offset = sb_inline_offset(src, nd->pos);
            f->links[f->nlinks].node = nd;
            f->links[f->nlinks].xref = nd->kind == SB_IN_XREF;
            f->links[f->nlinks].dest = nd->s;
            f->nlinks++;
        }
        if (nd->kind == SB_IN_EM || nd->kind == SB_IN_STRONG || nd->kind == SB_IN_LINK)
            collect_links(f, src, nd->kids, nd->nkids);
    }
}

static int is_word_byte(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c >= 0x80;
}

static void add_word(facts *f) {
    if (f->words.len >= 2) {
        int inserted;
        sb_map_slot *s = sb_map_put(&f->terms, sb_buf_view(&f->words), &inserted);
        if (inserted) s->key = sb_arena_dup(&f->page->arena, f->words.data, f->words.len);
        s->num++;
    }
    sb_buf_clear(&f->words);
}

static void count_terms(facts *f, const sb_inline_src *src) {
    sb_buf_clear(&f->tmp);
    sb_search_text(&f->tmp, src->nodes, src->nnodes);
    sb_buf_clear(&f->words);
    for (size_t i = 0; i < f->tmp.len; i++) {
        unsigned char c = (unsigned char)f->tmp.data[i];
        if (is_word_byte(c)) sb_buf_byte(&f->words, (char)(c >= 'A' && c <= 'Z' ? c + 32 : c));
        else add_word(f);
    }
    add_word(f);
}

static void heading_facts(facts *f, sb_block *b) {
    sb_page *page = f->page;
    sb_buf_clear(&f->tmp);
    sb_plain_text(&f->tmp, b->inl.nodes, b->inl.nnodes);
    sb_buf_clear(&f->slug);
    sb_slug(&f->slug, sb_buf_view(&f->tmp));
    size_t base = f->slug.len;
    for (unsigned long k = 2; sb_map_get(&page->anchors, sb_buf_view(&f->slug)); k++) {
        f->slug.len = base;
        sb_buf_byte(&f->slug, '-');
        sb_buf_uint(&f->slug, k);
    }
    b->slug = sb_arena_slice(&page->arena, sb_buf_view(&f->slug));
    sb_map_put(&page->anchors, b->slug, NULL);
    if (b->level == 2 || b->level == 3) {
        SB_GROW(f->toc, f->ntoc, f->toc_cap);
        f->toc[f->ntoc].level = b->level;
        f->toc[f->ntoc].slug = b->slug;
        f->toc[f->ntoc].plain = sb_arena_slice(&page->arena, sb_buf_view(&f->tmp));
        f->ntoc++;
    }
}

static void walk(facts *f, sb_blocks *blocks) {
    for (size_t i = 0; i < blocks->count; i++) {
        sb_block *b = &blocks->items[i];
        switch (b->kind) {
        case SB_BLOCK_HEADING:
        case SB_BLOCK_PARAGRAPH:
            if (b->kind == SB_BLOCK_HEADING) heading_facts(f, b);
            collect_links(f, &b->inl, b->inl.nodes, b->inl.nnodes);
            if (!f->page->draft) count_terms(f, &b->inl);
            break;
        case SB_BLOCK_CODE: break;
        case SB_BLOCK_QUOTE: walk(f, &b->children); break;
        case SB_BLOCK_LIST:
            for (size_t k = 0; k < b->nitems; k++) walk(f, &b->items[k]);
            break;
        }
    }
}

static int cmp_link(const void *a, const void *b) {
    const sb_link_ref *x = a, *y = b;
    return x->offset < y->offset ? -1 : (x->offset > y->offset ? 1 : 0);
}

void sb_page_facts(sb_page *page) {
    facts f;
    memset(&f, 0, sizeof f);
    f.page = page;
    walk(&f, &page->blocks);
    sb_arena *a = &page->arena;

    page->ntoc = f.ntoc;
    page->toc = sb_arena_alloc(a, (f.ntoc ? f.ntoc : 1) * sizeof *page->toc);
    if (f.ntoc) memcpy(page->toc, f.toc, f.ntoc * sizeof *page->toc);

    /* offsets are distinct, so an unstable sort is deterministic */
    if (f.nlinks > 1) qsort(f.links, f.nlinks, sizeof *f.links, cmp_link);
    page->nlinks = f.nlinks;
    page->links = sb_arena_alloc(a, (f.nlinks ? f.nlinks : 1) * sizeof *page->links);
    if (f.nlinks) memcpy(page->links, f.links, f.nlinks * sizeof *page->links);

    page->nterms = f.terms.count;
    page->terms = sb_arena_alloc(a, (f.terms.count ? f.terms.count : 1) * sizeof *page->terms);
    size_t n = 0;
    for (size_t i = 0; i < f.terms.cap; i++) {
        if (!f.terms.slots[i].key) continue;
        page->terms[n].term = sb_slice_of(f.terms.slots[i].key, f.terms.slots[i].klen);
        page->terms[n].count = f.terms.slots[i].num;
        n++;
    }
    sb_buf_clear(&f.tmp);
    sb_render_toc(&f.tmp, page);
    page->toc_html = sb_arena_slice(a, sb_buf_view(&f.tmp));

    free(f.toc);
    free(f.links);
    sb_map_free(&f.terms);
    sb_buf_free(&f.tmp);
    sb_buf_free(&f.slug);
    sb_buf_free(&f.words);
}
