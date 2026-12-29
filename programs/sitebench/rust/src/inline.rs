//! Inline syntax (spec/m2.md section 5): escapes, code spans, links,
//! cross-references and emphasis, parsed into a node tree.
//!
//! Every scan that the reference does with a forward search (`)`, `]]`,
//! bad destination bytes, closing backtick runs, closing emphasis
//! delimiters) uses a precomputed "next position" table, so one heading or
//! paragraph is parsed in linear (or n log n) time.

use std::collections::HashMap;

use crate::escape::escape_into;
use crate::text::Span;

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Node {
    Text(Vec<u8>),
    /// Code span content, a span of the block's joined text.
    Code(Span),
    Em(Vec<Node>),
    Strong(Vec<Node>),
    /// `[LABEL](DEST)`; `id` indexes the page's link facts.
    Link { id: usize, label: Vec<Node> },
    /// `[[TARGET]]`; `id` indexes the page's link facts.
    Xref { id: usize },
}

/// A heading's or paragraph's inline content.
#[derive(Clone, Debug, Default)]
pub struct InlineBlock {
    /// The source segments joined with LF.
    pub text: Vec<u8>,
    pub nodes: Vec<Node>,
}

/// An outbound link of a page, in the order the parser met it.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct LinkFact {
    pub xref: bool,
    /// DEST of a link, TARGET of a cross-reference.
    pub dest: Vec<u8>,
    /// File offset of the `[` (or `[[`).
    pub offset: usize,
}

fn is_punct(c: u8) -> bool {
    c.is_ascii_punctuation()
}

fn is_inline_ws(c: u8) -> bool {
    c == b' ' || c == b'\t' || c == b'\n'
}

/// `next[p]` = the smallest q >= p with `pred(q)`, or n.
fn next_table(n: usize, pred: impl Fn(usize) -> bool) -> Vec<u32> {
    let mut v = vec![n as u32; n + 1];
    for p in (0..n).rev() {
        v[p] = if pred(p) { p as u32 } else { v[p + 1] };
    }
    v
}

/// Forward-search tables over the full text, built on first use.
#[derive(Default)]
struct LinkTables {
    /// `)` and bytes not allowed in a link destination.
    dest: Option<(Vec<u32>, Vec<u32>)>,
    /// `]]` and bytes not allowed in a cross-reference target.
    xref: Option<(Vec<u32>, Vec<u32>)>,
}

enum Tok {
    Text(Vec<u8>),
    Code(Span),
    Star { size: u8, open: bool, close: bool },
    Link { id: usize, label: Vec<Tok> },
    Xref { id: usize },
}

struct Tokenizer<'t> {
    text: &'t [u8],
    /// Joined-text start of each segment and its file offset.
    seg_starts: &'t [usize],
    seg_offs: &'t [usize],
    /// Raw maximal backtick runs: length -> ascending start positions.
    runs: Option<HashMap<usize, Vec<usize>>>,
    tables: LinkTables,
}

impl Tokenizer<'_> {
    fn file_offset(&self, pos: usize) -> usize {
        let k = self.seg_starts.partition_point(|&s| s <= pos) - 1;
        self.seg_offs[k] + (pos - self.seg_starts[k])
    }

    fn runs(&mut self) -> &HashMap<usize, Vec<usize>> {
        let text = self.text;
        self.runs.get_or_insert_with(|| {
            let mut m: HashMap<usize, Vec<usize>> = HashMap::new();
            let mut i = 0;
            while i < text.len() {
                if text[i] == b'`' {
                    let n = text[i..].iter().take_while(|&&c| c == b'`').count();
                    m.entry(n).or_default().push(i);
                    i += n;
                } else {
                    i += 1;
                }
            }
            m
        })
    }

    /// (next `)`, next byte not allowed in DEST).
    fn dest_tables(&mut self) -> &(Vec<u32>, Vec<u32>) {
        let t = self.text;
        let n = t.len();
        self.tables.dest.get_or_insert_with(|| {
            (next_table(n, |p| t[p] == b')'), next_table(n, |p| matches!(t[p], b' ' | b'\t' | b'\n' | b'(')))
        })
    }

    /// (next `]]`, next byte not allowed in TARGET).
    fn xref_tables(&mut self) -> &(Vec<u32>, Vec<u32>) {
        let t = self.text;
        let n = t.len();
        self.tables.xref.get_or_insert_with(|| {
            (
                next_table(n, |p| t[p] == b']' && p + 1 < n && t[p + 1] == b']'),
                next_table(n, |p| matches!(t[p], b' ' | b'\t' | b'\n' | b']')),
            )
        })
    }

    /// Start of the first raw backtick run of exactly `n` at or after
    /// `from`, before `end`.
    fn closing_run(&mut self, n: usize, from: usize, end: usize) -> Option<usize> {
        let v = self.runs().get(&n)?;
        let k = v.partition_point(|&p| p < from);
        v.get(k).copied().filter(|&p| p < end)
    }

    fn tokenize(&mut self, start: usize, end: usize, allow_links: bool, links: &mut Vec<LinkFact>) -> Vec<Tok> {
        let text = self.text;
        let mut toks = Vec::new();
        let mut buf: Vec<u8> = Vec::new();
        fn flush(toks: &mut Vec<Tok>, buf: &mut Vec<u8>) {
            if !buf.is_empty() {
                toks.push(Tok::Text(std::mem::take(buf)));
            }
        }
        let mut i = start;
        while i < end {
            let c = text[i];
            if c == b'\\' && i + 1 < end && is_punct(text[i + 1]) {
                buf.push(text[i + 1]);
                i += 2;
            } else if c == b'`' {
                let n = text[i..end].iter().take_while(|&&b| b == b'`').count();
                match self.closing_run(n, i + n, end) {
                    Some(found) => {
                        flush(&mut toks, &mut buf);
                        toks.push(Tok::Code(Span::new(i + n, found)));
                        i = found + n;
                    }
                    None => {
                        buf.extend_from_slice(&text[i..i + n]);
                        i += n;
                    }
                }
            } else if c == b'[' && allow_links {
                // Links are only recognized in the full text, so `end` is
                // the text length and the tables apply directly.
                if i + 1 < end && text[i + 1] == b'[' {
                    let (dbl, bad) = self.xref_tables();
                    let j = dbl[i + 2] as usize;
                    if j < end && j > i + 2 && bad[i + 2] as usize >= j {
                        flush(&mut toks, &mut buf);
                        let id = links.len();
                        links.push(LinkFact { xref: true, dest: text[i + 2..j].to_vec(), offset: self.file_offset(i) });
                        toks.push(Tok::Xref { id });
                        i = j + 2;
                        continue;
                    }
                }
                let mut k = i + 1;
                let mut ok = false;
                while k < end {
                    match text[k] {
                        b'\\' if k + 1 < end => {
                            k += 2;
                            continue;
                        }
                        b'[' => break,
                        b']' => {
                            ok = true;
                            break;
                        }
                        _ => k += 1,
                    }
                }
                if ok && k + 1 < end && text[k + 1] == b'(' {
                    let (paren, bad) = self.dest_tables();
                    let m = paren[k + 2] as usize;
                    if m < end && m > k + 2 && bad[k + 2] as usize >= m {
                        flush(&mut toks, &mut buf);
                        let id = links.len();
                        links.push(LinkFact { xref: false, dest: text[k + 2..m].to_vec(), offset: self.file_offset(i) });
                        let label = self.tokenize(i + 1, k, false, links);
                        toks.push(Tok::Link { id, label });
                        i = m + 1;
                        continue;
                    }
                }
                buf.push(c);
                i += 1;
            } else if c == b'*' {
                let n = text[i..end].iter().take_while(|&&b| b == b'*').count();
                flush(&mut toks, &mut buf);
                let mut p = i;
                let sizes = std::iter::repeat_n(2u8, n / 2).chain(std::iter::repeat_n(1u8, n % 2));
                for s in sizes {
                    let su = s as usize;
                    let open = p + su < end && !is_inline_ws(text[p + su]);
                    let close = p > start && !is_inline_ws(text[p - 1]);
                    toks.push(Tok::Star { size: s, open, close });
                    p += su;
                }
                i += n;
            } else {
                // Copy the run of bytes up to the next one that can start syntax.
                let run = text[i + 1..end].iter().position(|&b| matches!(b, b'\\' | b'`' | b'[' | b'*'));
                let stop = run.map_or(end, |r| i + 1 + r);
                buf.extend_from_slice(&text[i..stop]);
                i = stop;
            }
        }
        flush(&mut toks, &mut buf);
        toks
    }
}

fn push_text(out: &mut Vec<Node>, t: &[u8]) {
    if let Some(Node::Text(prev)) = out.last_mut() {
        prev.extend_from_slice(t);
    } else {
        out.push(Node::Text(t.to_vec()));
    }
}

/// Emphasis matching over one token list.
fn build(mut toks: Vec<Tok>) -> Vec<Node> {
    let n = toks.len();
    let closer = |size: u8| {
        next_table(n, |j| matches!(toks[j], Tok::Star { size: s, close: true, .. } if s == size))
    };
    let next = [closer(1), closer(2)];
    build_range(&mut toks, 0, n, &next)
}

fn build_range(toks: &mut [Tok], a: usize, b: usize, next: &[Vec<u32>; 2]) -> Vec<Node> {
    let mut out = Vec::new();
    let mut i = a;
    while i < b {
        match &mut toks[i] {
            Tok::Star { size, open, .. } => {
                let size = *size;
                if *open {
                    let from = (i + 2).min(toks.len());
                    let j = next[size as usize - 1][from] as usize;
                    if j < b {
                        let inner = build_range(toks, i + 1, j, next);
                        out.push(if size == 2 { Node::Strong(inner) } else { Node::Em(inner) });
                        i = j + 1;
                        continue;
                    }
                }
                push_text(&mut out, if size == 2 { b"**" } else { b"*" });
            }
            Tok::Text(t) => {
                if let Some(Node::Text(prev)) = out.last_mut() {
                    prev.extend_from_slice(t);
                } else {
                    out.push(Node::Text(std::mem::take(t)));
                }
            }
            Tok::Code(s) => out.push(Node::Code(*s)),
            Tok::Link { id, label } => {
                let id = *id;
                let label = build(std::mem::take(label));
                out.push(Node::Link { id, label });
            }
            Tok::Xref { id } => out.push(Node::Xref { id: *id }),
        }
        i += 1;
    }
    out
}

/// Parse the inline content made of `segs` (spans of `data`, joined with
/// LF). Links found are appended to `links`.
pub fn parse(data: &[u8], segs: &[Span], links: &mut Vec<LinkFact>) -> InlineBlock {
    let total: usize = segs.iter().map(|s| s.len() + 1).sum();
    let mut text = Vec::with_capacity(total);
    let mut seg_starts = Vec::with_capacity(segs.len());
    let mut seg_offs = Vec::with_capacity(segs.len());
    for (k, s) in segs.iter().enumerate() {
        if k > 0 {
            text.push(b'\n');
        }
        seg_starts.push(text.len());
        seg_offs.push(s.start);
        text.extend_from_slice(s.of(data));
    }
    if segs.is_empty() {
        seg_starts.push(0);
        seg_offs.push(0);
    }
    let mut tk = Tokenizer { text: &text, seg_starts: &seg_starts, seg_offs: &seg_offs, runs: None, tables: LinkTables::default() };
    let toks = tk.tokenize(0, text.len(), true, links);
    let nodes = build(toks);
    InlineBlock { text, nodes }
}

/// Plain text (slugs, table of contents): code spans and cross-reference
/// targets contribute their raw text.
pub fn plain_text(out: &mut Vec<u8>, inl: &InlineBlock, nodes: &[Node], links: &[LinkFact]) {
    for nd in nodes {
        match nd {
            Node::Text(t) => out.extend_from_slice(t),
            Node::Code(s) => out.extend_from_slice(s.of(&inl.text)),
            Node::Em(c) | Node::Strong(c) | Node::Link { label: c, .. } => plain_text(out, inl, c, links),
            Node::Xref { id } => out.extend_from_slice(&links[*id].dest),
        }
    }
}

/// Search text: like plain text, but code spans and cross-references are a
/// single space.
pub fn search_text(out: &mut Vec<u8>, nodes: &[Node]) {
    for nd in nodes {
        match nd {
            Node::Text(t) => out.extend_from_slice(t),
            Node::Em(c) | Node::Strong(c) | Node::Link { label: c, .. } => search_text(out, c),
            Node::Code(_) | Node::Xref { .. } => out.push(b' '),
        }
    }
}

/// What rendering needs for each link fact: the href and, for a
/// cross-reference, its label (the target title, or a slot for it).
pub trait LinkView {
    fn href(&self, id: usize) -> &[u8];
    /// Append the label of cross-reference `id` to `out`.
    fn xref_label(&self, out: &mut Vec<u8>, id: usize);
}

pub fn render(out: &mut Vec<u8>, inl: &InlineBlock, nodes: &[Node], lv: &dyn LinkView) {
    for nd in nodes {
        match nd {
            Node::Text(t) => escape_into(out, t),
            Node::Code(s) => {
                out.extend_from_slice(b"<code>");
                escape_into(out, s.of(&inl.text));
                out.extend_from_slice(b"</code>");
            }
            Node::Em(c) => {
                out.extend_from_slice(b"<em>");
                render(out, inl, c, lv);
                out.extend_from_slice(b"</em>");
            }
            Node::Strong(c) => {
                out.extend_from_slice(b"<strong>");
                render(out, inl, c, lv);
                out.extend_from_slice(b"</strong>");
            }
            Node::Link { id, label } => {
                out.extend_from_slice(b"<a href=\"");
                escape_into(out, lv.href(*id));
                out.extend_from_slice(b"\">");
                render(out, inl, label, lv);
                out.extend_from_slice(b"</a>");
            }
            Node::Xref { id } => {
                out.extend_from_slice(b"<a href=\"");
                escape_into(out, lv.href(*id));
                out.extend_from_slice(b"\">");
                lv.xref_label(out, *id);
                out.extend_from_slice(b"</a>");
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Hrefs;
    impl LinkView for Hrefs {
        fn href(&self, _: usize) -> &[u8] {
            b"H"
        }
        fn xref_label(&self, out: &mut Vec<u8>, _: usize) {
            out.push(b'T');
        }
    }

    fn html(src: &[u8]) -> String {
        let mut links = Vec::new();
        let inl = parse(src, &[Span::new(0, src.len())], &mut links);
        let mut out = Vec::new();
        render(&mut out, &inl, &inl.nodes, &Hrefs);
        String::from_utf8(out).unwrap()
    }

    #[test]
    fn inline_cases() {
        assert_eq!(html(b"*a* **b** ***c***"), "<em>a</em> <strong>b</strong> <strong>*c</strong>*");
        assert_eq!(html(b"**"), "**");
        assert_eq!(html(b"a * b *c*"), "a * b <em>c</em>");
        assert_eq!(html(b"`a``b` ``x"), "<code>a``b</code> ``x");
        assert_eq!(html(b"[x *y*](a.md) [[t]] [n](a b)"), "<a href=\"H\">x <em>y</em></a> <a href=\"H\">T</a> [n](a b)");
        assert_eq!(html(b"\\*a\\* \\q"), "*a* \\q");
        assert_eq!(html(b"[a[b](c)"), "[a<a href=\"H\">b</a>");
    }
}
