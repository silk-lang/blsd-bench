#include "sb_render.h"

void sb_slug(sb_buf *out, sb_slice s) {
    size_t base = out->len;
    int last_dash = 1; /* suppresses leading dashes */
    for (size_t i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        char o;
        if (c >= 'A' && c <= 'Z') o = (char)(c + 32);
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c >= 0x80) o = (char)c;
        else if (c == '-' || c == ' ' || c == '\t' || c == '\n') o = '-';
        else continue; /* other ASCII is dropped */
        if (o == '-') {
            if (last_dash) continue;
            last_dash = 1;
        } else {
            last_dash = 0;
        }
        sb_buf_byte(out, o);
    }
    if (out->len > base && out->data[out->len - 1] == '-') {
        out->len--;
        out->data[out->len] = '\0';
    }
    if (out->len == base) sb_buf_str(out, "section");
}
