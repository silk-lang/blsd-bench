/* Templates: compiled once per build into a node tree, checked against the
 * page and navigation scopes, then rendered per page. */
#ifndef SB_TEMPLATE_H
#define SB_TEMPLATE_H

#include <stddef.h>
#include "sb_buf.h"
#include "sb_diag.h"
#include "sb_map.h"

typedef enum {
    SB_F_SITE_TITLE,
    SB_F_BASE_URL,
    SB_F_ROOT,
    SB_F_URL,
    SB_F_TITLE,
    SB_F_WEIGHT,
    SB_F_BODY,
    SB_F_TOC,
    SB_F_TAGS,
    SB_F_NAME,
    SB_F_DEPTH,
    SB_F_PAGES,
    SB_F_COUNT,
    SB_F_UNKNOWN = SB_F_COUNT
} sb_field;

typedef enum { SB_SCOPE_PAGE, SB_SCOPE_NAV, SB_SCOPE_TAG, SB_SCOPE_NAV_ITEM, SB_SCOPE_COUNT } sb_scope_kind;

typedef enum { SB_TN_LIT, SB_TN_VAR, SB_TN_IF, SB_TN_EACH, SB_TN_PARTIAL } sb_tnode_kind;

typedef struct sb_tnode sb_tnode;

typedef struct {
    sb_tnode *items;
    size_t count;
    size_t cap;
} sb_tnodes;

struct sb_template;

struct sb_tnode {
    sb_tnode_kind kind;
    sb_slice text;  /* LIT: literal bytes; PARTIAL: template name */
    sb_field field; /* VAR, IF, EACH */
    size_t off;     /* offset of the tag's `{{` */
    sb_tnodes body; /* IF: then; EACH: loop body */
    sb_tnodes alt;  /* IF: else */
    const struct sb_template *partial; /* resolved by sb_templates_check */
};

typedef struct sb_template {
    char *name; /* stem, NUL-terminated */
    char *path; /* `templates/NAME.html` */
    char *source;
    size_t source_len;
    sb_tnodes nodes;
    unsigned long long hash; /* FNV-1a 64 of the source */
    int changed;             /* hash differs from the cache, or new */
    int closure_changed;     /* itself or a reachable partial changed */
    unsigned visit;          /* scratch mark for closure walks */
} sb_template;

typedef struct sb_templates {
    sb_template **items; /* in file name order */
    size_t count;
    size_t cap;
    sb_map by_name;
} sb_templates;

/* Parse `source` (taken over) into t. 0, or -1 with `diag` set. */
int sb_template_parse(sb_template *t, char *source, size_t len, sb_diag *diag);
/* Register a parsed template. */
void sb_templates_add(sb_templates *ts, sb_template *t);
const sb_template *sb_templates_find(const sb_templates *ts, sb_slice name);
/* Check every non-partial template in name order (m2 section 8). */
int sb_templates_check(sb_templates *ts, sb_diag *diag);
void sb_templates_free(sb_templates *ts);
/* Set closure_changed on every template from the `changed` flags (m3 section 5). */
void sb_templates_closure(sb_templates *ts);

/* ---------------------------------------------------------------- render */

typedef struct {
    sb_slice site_title, base_url, root, url, title, weight, body, toc;
    const sb_slice *tags;
    size_t ntags;
} sb_page_scope;

typedef struct {
    sb_slice title, url, depth, weight;
    const sb_slice *tags;
    size_t ntags;
} sb_nav_item;

typedef struct {
    sb_slice site_title, base_url, root;
    const sb_nav_item *items;
    size_t nitems;
} sb_nav_scope;

/* One level of the scope chain (innermost first). */
typedef struct sb_scope {
    sb_scope_kind kind;
    const void *data; /* sb_page_scope, sb_nav_scope, sb_slice (tag) or sb_nav_item */
    const struct sb_scope *outer;
} sb_scope;

void sb_template_render(const sb_template *t, const sb_scope *scope, sb_buf *out);

#endif
