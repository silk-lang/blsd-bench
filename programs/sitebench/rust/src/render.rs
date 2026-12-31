//! Block tree to HTML (spec/m2.md section 7) and the table of contents.

use crate::blocks::Block;
use crate::escape::escape_into;
use crate::inline::{self, LinkView};
use crate::text::push_int;

/// Append blocks rendered and joined with LF.
pub fn render_blocks(out: &mut Vec<u8>, data: &[u8], blocks: &[Block], lv: &dyn LinkView) {
    for (i, b) in blocks.iter().enumerate() {
        if i > 0 {
            out.push(b'\n');
        }
        render_block(out, data, b, lv);
    }
}

fn render_block(out: &mut Vec<u8>, data: &[u8], b: &Block, lv: &dyn LinkView) {
    match b {
        Block::Heading { level, inl, slug } => {
            let d = b'0' + level;
            out.extend_from_slice(b"<h");
            out.push(d);
            out.extend_from_slice(b" id=\"");
            out.extend_from_slice(slug);
            out.extend_from_slice(b"\">");
            inline::render(out, inl, &inl.nodes, lv);
            out.extend_from_slice(b"</h");
            out.push(d);
            out.push(b'>');
        }
        Block::Para(inl) => {
            out.extend_from_slice(b"<p>");
            inline::render(out, inl, &inl.nodes, lv);
            out.extend_from_slice(b"</p>");
        }
        Block::Code { lang, lines } => {
            out.extend_from_slice(b"<pre><code");
            if !lang.is_empty() {
                out.extend_from_slice(b" class=\"language-");
                escape_into(out, lang.of(data));
                out.push(b'"');
            }
            out.push(b'>');
            for l in lines {
                escape_into(out, l.of(data));
                out.push(b'\n');
            }
            out.extend_from_slice(b"</code></pre>");
        }
        Block::Quote(children) => {
            if children.is_empty() {
                out.extend_from_slice(b"<blockquote></blockquote>");
            } else {
                out.extend_from_slice(b"<blockquote>\n");
                render_blocks(out, data, children, lv);
                out.extend_from_slice(b"\n</blockquote>");
            }
        }
        Block::List { ordered, start, items } => {
            if !ordered {
                out.extend_from_slice(b"<ul>\n");
            } else if *start == 1 {
                out.extend_from_slice(b"<ol>\n");
            } else {
                out.extend_from_slice(b"<ol start=\"");
                push_int(out, *start as i64);
                out.extend_from_slice(b"\">\n");
            }
            for (k, item) in items.iter().enumerate() {
                if k > 0 {
                    out.push(b'\n');
                }
                out.extend_from_slice(b"<li>");
                for (idx, child) in item.iter().enumerate() {
                    if idx > 0 {
                        out.push(b'\n');
                    }
                    match child {
                        Block::Para(inl) if idx == 0 => inline::render(out, inl, &inl.nodes, lv),
                        _ => render_block(out, data, child, lv),
                    }
                }
                out.extend_from_slice(b"</li>");
            }
            out.extend_from_slice(if *ordered { b"\n</ol>" } else { b"\n</ul>" });
        }
    }
}

/// Append a heading of level 2 or 3 to the table of contents.
pub fn toc_entry(out: &mut Vec<u8>, level: u8, slug: &[u8], plain: &[u8]) {
    if out.is_empty() {
        out.extend_from_slice(b"<ul class=\"toc\">\n");
    }
    out.extend_from_slice(b"<li class=\"toc-");
    out.push(b'0' + level);
    out.extend_from_slice(b"\"><a href=\"#");
    out.extend_from_slice(slug);
    out.extend_from_slice(b"\">");
    escape_into(out, plain);
    out.extend_from_slice(b"</a></li>\n");
}

/// End the table of contents, which stays empty without entries.
pub fn close_toc(out: &mut Vec<u8>) {
    if !out.is_empty() {
        out.extend_from_slice(b"</ul>");
    }
}
