#include "sb_stats.h"
#include "sb_buf.h"
#include "sb_fs.h"

#include <stdlib.h>

static void line(sb_buf *b, const char *name, unsigned long long v) {
    sb_buf_str(b, name);
    sb_buf_byte(b, ' ');
    sb_buf_uint(b, v);
    sb_buf_byte(b, '\n');
}

int sb_stats_write(const sb_stats *s, const char *path) {
    sb_buf b = {0};
    line(&b, "files_discovered", s->files_discovered);
    line(&b, "bytes_read", s->bytes_read);
    line(&b, "pages_parsed", s->pages_parsed);
    line(&b, "pages_rendered", s->pages_rendered);
    line(&b, "outputs_written", s->outputs_written);
    line(&b, "outputs_deleted", s->outputs_deleted);
    line(&b, "links_resolved", s->links_resolved);
    line(&b, "index_terms", s->index_terms);
    line(&b, "terms_changed", s->terms_changed);
    line(&b, "cache_used", s->cache_used);
    line(&b, "cache_bytes", s->cache_bytes);
    int rc = sb_write_file(path, b.data, b.len);
    sb_buf_free(&b);
    return rc;
}
