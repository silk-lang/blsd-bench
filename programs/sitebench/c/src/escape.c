#include "sb_render.h"

static void escape(sb_buf *out, sb_slice s, int apos) {
    size_t run = 0; /* start of the pending unescaped run */
    sb_buf_reserve(out, s.len);
    for (size_t i = 0; i < s.len; i++) {
        const char *rep;
        switch (s.ptr[i]) {
        case '&': rep = "&amp;"; break;
        case '<': rep = "&lt;"; break;
        case '>': rep = "&gt;"; break;
        case '"': rep = "&quot;"; break;
        case '\'':
            if (!apos) continue;
            rep = "&apos;";
            break;
        default: continue;
        }
        sb_buf_push(out, s.ptr + run, i - run);
        sb_buf_str(out, rep);
        run = i + 1;
    }
    sb_buf_push(out, s.ptr + run, s.len - run);
}

void sb_escape_text(sb_buf *out, sb_slice s) { escape(out, s, 0); }

void sb_escape_xml(sb_buf *out, sb_slice s) { escape(out, s, 1); }

void sb_json_string(sb_buf *out, sb_slice s) {
    static const char hex[] = "0123456789abcdef";
    sb_buf_byte(out, '"');
    size_t run = 0;
    for (size_t i = 0; i < s.len; i++) {
        unsigned char c = (unsigned char)s.ptr[i];
        if (c != '"' && c != '\\' && c >= 0x20) continue;
        sb_buf_push(out, s.ptr + run, i - run);
        if (c == '"') sb_buf_str(out, "\\\"");
        else if (c == '\\') sb_buf_str(out, "\\\\");
        else {
            char u[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 15]};
            sb_buf_push(out, u, sizeof u);
        }
        run = i + 1;
    }
    sb_buf_push(out, s.ptr + run, s.len - run);
    sb_buf_byte(out, '"');
}
