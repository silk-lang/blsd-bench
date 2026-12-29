/* Pages: front matter, block tree with source offsets, inline nodes and the
 * per-page facts (anchors, toc, links, terms) the global phases use. */
#ifndef SB_PAGE_H
#define SB_PAGE_H

#include <stddef.h>
#include "sb_buf.h"
#include "sb_diag.h"
#include "sb_map.h"
#include "sb_text.h"

#define SB_MAX_DEPTH 8

/* ---------------------------------------------------------------- inline */

typedef enum {
    SB_IN_TEXT,   /* s: unescaped text */
    SB_IN_CODE,   /* s: verbatim content */
    SB_IN_EM,     /* kids */
    SB_IN_STRONG, /* kids */
    SB_IN_LINK,   /* s: destination, kids: label, href once resolved */
    SB_IN_XREF    /* s: target, href and label (target page path) once resolved */
} sb_inline_kind;

typedef struct sb_inline sb_inline;
struct sb_inline {
    sb_inline_kind kind;
    sb_slice s;
    size_t pos; /* LINK, XREF: index of the `[` in the inline source text */
    sb_inline *kids;
    size_t nkids;
    sb_slice href;
    sb_slice label;
};

/* The text of one heading or paragraph: segments joined with LF, each with
 * the file offset of its first byte. */
typedef struct {
    sb_slice text;
    size_t nseg;
    size_t *seg_start; /* index of segment k in `text` */
    size_t *seg_off;   /* file offset of segment k */
    sb_inline *nodes;
    size_t nnodes;
} sb_inline_src;

size_t sb_inline_offset(const sb_inline_src *src, size_t pos);
/* Parse src->text into src->nodes (allocated in `arena`). */
void sb_parse_inline(sb_inline_src *src, sb_arena *arena);
void sb_plain_text(sb_buf *out, const sb_inline *nodes, size_t n);
void sb_search_text(sb_buf *out, const sb_inline *nodes, size_t n);

/* ---------------------------------------------------------------- blocks */

typedef enum {
    SB_BLOCK_HEADING,
    SB_BLOCK_PARAGRAPH,
    SB_BLOCK_CODE,
    SB_BLOCK_QUOTE,
    SB_BLOCK_LIST
} sb_block_kind;

typedef struct sb_block sb_block;

typedef struct {
    sb_block *items;
    size_t count;
} sb_blocks;

struct sb_block {
    sb_block_kind kind;
    int level;         /* heading */
    sb_inline_src inl; /* heading, paragraph */
    sb_slice slug;     /* heading: final unique slug */
    sb_slice lang;     /* code */
    sb_slice *code;    /* code lines */
    size_t ncode;
    sb_blocks children; /* quote */
    int ordered;        /* list */
    unsigned long start;
    sb_blocks *items;
    size_t nitems;
};

/* ---------------------------------------------------------------- page */

typedef struct {
    int level;
    sb_slice slug;
    sb_slice plain;
} sb_toc_entry;

typedef struct {
    size_t offset; /* file offset of the `[` */
    int xref;      /* 0: [label](dest), 1: [[dest]] */
    sb_slice dest;
    sb_inline *node; /* NULL for facts loaded from the cache */
} sb_link_ref;

/* A cross-reference label slot in a rendered body: the escaped title of the
 * page `target` goes at byte `at` (m3 section 3). */
typedef struct {
    size_t at;
    sb_slice target;
} sb_slot;

typedef struct {
    sb_slice term;
    size_t count;
} sb_term_count;

struct sb_template;

typedef struct sb_page {
    sb_arena arena;   /* owns everything below except `data` */
    const char *path; /* relative to SRC, NUL-terminated */
    char *data;       /* owned source bytes */
    size_t len;
    sb_lines lines;

    /* front matter */
    sb_slice title;
    long weight;
    sb_slice *tags;
    size_t ntags;
    int draft;
    sb_slice template_name;
    long template_off; /* file offset of the `template:` line, or -1 */
    const struct sb_template *tpl;

    sb_blocks blocks;

    /* facts */
    sb_slice url;    /* `a/b.html` */
    size_t ndirs;    /* directories in url */
    sb_map anchors;  /* final slugs */
    sb_toc_entry *toc;
    size_t ntoc;
    sb_link_ref *links; /* in offset order */
    size_t nlinks;
    sb_term_count *terms; /* published pages only, unordered */
    size_t nterms;
    sb_slice toc_html; /* rendered table of contents */

    /* incremental state (m3) */
    unsigned long long hash; /* FNV-1a 64 of the source */
    int reparsed;            /* parsed this build (else facts from the cache) */
    int title_changed;       /* published before and now, with another title */
    int has_body;            /* published pages, once rendered */
    sb_slice body;           /* rendered body without xref labels */
    sb_slot *slots;
    size_t nslots;
    int has_out_hash;
    unsigned long long out_hash; /* hash of the output last written */
} sb_page;

struct sb_templates;

/* Split lines, parse and validate front matter (template names resolved
 * against `tpls`), parse the body and derive the page facts.
 * 0, or -1 with `diag` set. */
int sb_parse_page(sb_page *page, const struct sb_templates *tpls, sb_diag *diag);
/* Body parse into blocks. 0, or -1 with `diag` set. */
int sb_parse_body(sb_page *page, size_t first_line, sb_diag *diag);
/* Slugs, anchors, toc, links and terms (no errors). */
void sb_page_facts(sb_page *page);
/* url and ndirs from path (`content/a/b.md` -> `a/b.html`). */
void sb_page_set_url(sb_page *page, sb_arena *arena);
void sb_page_free(sb_page *page);

#endif
