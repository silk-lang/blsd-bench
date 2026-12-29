#include "sb_site.h"

#include <stdlib.h>
#include <string.h>

static const char *const CONF = "site.conf";

static int good_base_url(sb_slice v) {
    if (!(sb_slice_starts(v, "http://") || sb_slice_starts(v, "https://")) || !sb_slice_ends(v, "/")) return 0;
    for (size_t i = 0; i < v.len; i++) {
        unsigned char c = (unsigned char)v.ptr[i];
        if (c <= 0x20 || c == '"' || c == '<' || c == '>') return 0;
    }
    return 1;
}

int sb_parse_config(sb_config *conf, char *data, size_t len, sb_diag *diag) {
    conf->data = data;
    conf->len = len;
    long bad = sb_utf8_first_invalid(data, len);
    if (bad >= 0) return sb_diag_set(diag, SB_ERR_BAD_UTF8, CONF, (size_t)bad);
    sb_lines lines;
    sb_split_lines(data, len, &lines);
    int have_title = 0, have_url = 0, rc = 0;
    for (size_t i = 0; i < lines.count && rc == 0; i++) {
        sb_slice line = sb_line_slice(data, lines.items[i]);
        size_t off = lines.items[i].start;
        if (sb_is_blank(line)) continue;
        sb_slice key, value;
        if (!sb_parse_entry(line, &key, &value)) {
            rc = sb_diag_set(diag, SB_ERR_CONFIG, CONF, off);
        } else if (sb_slice_eq(key, "title") && !have_title) {
            if (value.len == 0) rc = sb_diag_set(diag, SB_ERR_BAD_VALUE, CONF, off);
            conf->title = value;
            have_title = 1;
        } else if (sb_slice_eq(key, "base_url") && !have_url) {
            if (!good_base_url(value)) rc = sb_diag_set(diag, SB_ERR_BAD_VALUE, CONF, off);
            conf->base_url = value;
            have_url = 1;
        } else {
            rc = sb_diag_set(diag, SB_ERR_CONFIG, CONF, off);
        }
    }
    sb_lines_free(&lines);
    if (rc == 0 && (!have_title || !have_url)) rc = sb_diag_set(diag, SB_ERR_CONFIG, CONF, len);
    return rc;
}

void sb_config_free(sb_config *conf) {
    free(conf->data);
    memset(conf, 0, sizeof *conf);
}
