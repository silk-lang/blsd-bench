/* HTML escaping, slugs and block rendering. */
#ifndef SB_RENDER_H
#define SB_RENDER_H

#include "sb_buf.h"
#include "sb_page.h"

/* Escape & < > " as HTML text, appending to `out`. */
void sb_escape_text(sb_buf *out, sb_slice s);
/* Text escaping plus ' as &apos; (sitemap locations). */
void sb_escape_xml(sb_buf *out, sb_slice s);
/* JSON string with quotes: escapes " \ and bytes below 0x20. */
void sb_json_string(sb_buf *out, sb_slice s);
/* Append the heading slug of unescaped text `s` (m1 section 3, LF as space). */
void sb_slug(sb_buf *out, sb_slice s);
typedef struct {
    sb_slot *items;
    size_t count;
    size_t cap;
} sb_slots;

/* Render blocks joined by one LF, no leading/trailing LF. Cross-reference
 * labels are left out; their positions and target pages go to `slots`. */
void sb_render_blocks(sb_buf *out, sb_slots *slots, const sb_blocks *blocks);
/* The table of contents fragment (empty without level 2/3 headings). */
void sb_render_toc(sb_buf *out, const sb_page *page);

#endif
