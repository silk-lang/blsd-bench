//! Inline syntax (spec/m2.md section 5): escapes, code spans, links,
//! cross-references and emphasis, parsed into a node tree.
//!
//! Tokens and nodes are spans of the text, so only a paragraph of several
//! lines needs memory of its own for its text. Forward searches remember
//! what they found, so text that looks like syntax over and over is not
//! searched each time.

use std::borrow::Cow;

use crate::escape::escape_into;
use crate::text::Span;

#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Node {
    /// A span of the block's joined text, as are code spans.
    Text(Span),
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
pub struct InlineBlock<'a> {
    /// The source segments joined with LF; a single one is not copied.
    pub text: Cow<'a, [u8]>,
    pub nodes: Vec<Node>,
}

/// An outbound link of a page. The parser meets them in file offset order.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct LinkFact<'a> {
    pub xref: bool,
    /// DEST of a link, TARGET of a cross-reference.
    pub dest: &'a [u8],
    /// File offset of the `[` (or `[[`).
    pub offset: usize,
}

fn is_punct(c: u8) -> bool {
    c.is_ascii_punctuation()
}

fn is_inline_ws(c: u8) -> bool {
    c == b' ' || c == b'\t' || c == b'\n'
}

#[derive(Clone, Copy)]
enum Tok {
    Text(Span),
    Code(Span),
    /// `closer` is the index of the star that can close this one, or
    /// `usize::MAX`.
    Star { span: Span, open: bool, close: bool, closer: usize },
    /// The label is the tokens `from..to` of [`Scratch::labels`].
    Link { id: usize, from: usize, to: usize },
    Xref { id: usize },
}

/// Memory that the blocks of a page use one after the other.
#[derive(Default)]
pub struct Scratch {
    toks: Vec<Tok>,
    labels: Vec<Tok>,
    /// Start of each segment in the joined text, and in the file.
    segs: Vec<(usize, usize)>,
}

/// Searches a text for a kind of place, from positions that mostly ascend:
/// the last place found is still the next one until a search starts after it.
#[derive(Default)]
struct Next {
    last: Option<(usize, usize)>,
}

impl Next {
    /// The first position from `from` on for which `is_it` holds, or `n`.
    fn find(&mut self, from: usize, n: usize, is_it: impl Fn(usize) -> bool) -> usize {
        match self.last {
            Some((start, found)) if start <= from && from <= found => found,
            _ => {
                let found = (from..n).find(|&p| is_it(p)).unwrap_or(n);
                self.last = Some((from, found));
                found
            }
        }
    }
}

struct Tokenizer<'t, 'a> {
    /// The page, and the text with its segments.
    data: &'a [u8],
    text: &'t [u8],
    segs: &'t [(usize, usize)],
    links: &'t mut Vec<LinkFact<'a>>,
    /// Backtick runs without a closing one: length and end of the search.
    unclosed: Vec<(usize, usize)>,
    /// `)` and bytes not allowed in a link destination.
    paren: Next,
    bad_dest: Next,
    /// `]]` and bytes not allowed in a cross-reference target.
    brackets: Next,
    bad_target: Next,
}

fn flush(toks: &mut Vec<Tok>, start: usize, end: usize) {
    if start < end {
        toks.push(Tok::Text(Span::new(start, end)));
    }
}

/// How often the byte at `i` repeats before `end`.
fn run_length(text: &[u8], i: usize, end: usize) -> usize {
    text[i..end].iter().take_while(|&&b| b == text[i]).count()
}

impl<'a> Tokenizer<'_, 'a> {
    fn file_offset(&self, pos: usize) -> usize {
        let (start, offset) = self.segs[self.segs.partition_point(|&(s, _)| s <= pos) - 1];
        offset + (pos - start)
    }

    /// Adds the link at `i` that leads to `dest`, which is within a line.
    fn add_link(&mut self, xref: bool, i: usize, dest: Span) -> usize {
        let start = self.file_offset(dest.start);
        self.links.push(LinkFact { xref, dest: &self.data[start..start + dest.len()], offset: self.file_offset(i) });
        self.links.len() - 1
    }

    /// Start of the first backtick run of exactly `n` in `from..end`.
    fn closing_run(&mut self, n: usize, from: usize, end: usize) -> Option<usize> {
        if self.unclosed.contains(&(n, end)) {
            return None;
        }
        let mut j = from;
        while j < end {
            if self.text[j] != b'`' {
                j += 1;
                continue;
            }
            let m = run_length(self.text, j, end);
            if m == n {
                return Some(j);
            }
            j += m;
        }
        self.unclosed.push((n, end));
        None
    }

    /// The target of the cross-reference at `i`, if there is one.
    fn xref_target(&mut self, i: usize) -> Option<Span> {
        let t = self.text;
        if !t[i..].starts_with(b"[[") {
            return None;
        }
        let from = i + 2;
        let close = self.brackets.find(from, t.len(), |p| t[p] == b']' && t.get(p + 1) == Some(&b']'));
        let ok = close < t.len()
            && close > from
            && self.bad_target.find(from, t.len(), |p| is_inline_ws(t[p]) || t[p] == b']') >= close;
        ok.then(|| Span::new(from, close))
    }

    /// End of the label and the destination of the link at `i`, if there is one.
    fn link_parts(&mut self, i: usize) -> Option<(usize, Span)> {
        let t = self.text;
        let mut k = i + 1;
        loop {
            match *t.get(k)? {
                b'\\' if k + 1 < t.len() => k += 2,
                b'[' => return None,
                b']' => break,
                _ => k += 1,
            }
        }
        if t.get(k + 1) != Some(&b'(') {
            return None;
        }
        let from = k + 2;
        let close = self.paren.find(from, t.len(), |p| t[p] == b')');
        let ok = close < t.len()
            && close > from
            && self.bad_dest.find(from, t.len(), |p| is_inline_ws(t[p]) || t[p] == b'(') >= close;
        ok.then(|| (k, Span::new(from, close)))
    }

    /// Adds the tokens of `start..end` to `toks`. Links are only recognized
    /// in the whole text, not in the label of a link: then `labels` is `None`.
    fn tokenize(&mut self, start: usize, end: usize, toks: &mut Vec<Tok>, mut labels: Option<&mut Vec<Tok>>) {
        let text = self.text;
        // Where the text starts that is in no token yet.
        let mut plain = start;
        let mut i = start;
        while i < end {
            match text[i] {
                b'\\' if i + 1 < end && is_punct(text[i + 1]) => {
                    flush(toks, plain, i);
                    plain = i + 1;
                    i += 2;
                }
                b'`' => {
                    let n = run_length(text, i, end);
                    if let Some(found) = self.closing_run(n, i + n, end) {
                        flush(toks, plain, i);
                        toks.push(Tok::Code(Span::new(i + n, found)));
                        i = found;
                        plain = found + n;
                    }
                    i += n;
                }
                b'[' if labels.is_some() => {
                    if let Some(target) = self.xref_target(i) {
                        flush(toks, plain, i);
                        toks.push(Tok::Xref { id: self.add_link(true, i, target) });
                        i = target.end + 2;
                        plain = i;
                    } else if let (Some((label_end, dest)), Some(labels)) = (self.link_parts(i), labels.as_deref_mut()) {
                        flush(toks, plain, i);
                        let id = self.add_link(false, i, dest);
                        let from = labels.len();
                        self.tokenize(i + 1, label_end, labels, None);
                        toks.push(Tok::Link { id, from, to: labels.len() });
                        i = dest.end + 1;
                        plain = i;
                    } else {
                        i += 1;
                    }
                }
                b'*' => {
                    flush(toks, plain, i);
                    let stop = i + run_length(text, i, end);
                    while i < stop {
                        let next = (i + 2).min(stop);
                        toks.push(Tok::Star {
                            span: Span::new(i, next),
                            open: next < end && !is_inline_ws(text[next]),
                            close: i > start && !is_inline_ws(text[i - 1]),
                            closer: usize::MAX,
                        });
                        i = next;
                    }
                    plain = stop;
                }
                _ => {
                    // On to the next byte that can start syntax.
                    let syntax = |&b: &u8| matches!(b, b'\\' | b'`' | b'[' | b'*');
                    i = text[i + 1..end].iter().position(syntax).map_or(end, |n| i + 1 + n);
                }
            }
        }
        flush(toks, plain, end);
    }
}

/// Finds for each star that can open the next one of its size that can close,
/// with something in between.
fn find_closers(toks: &mut [Tok]) {
    let mut next = [usize::MAX; 2];
    for i in (0..toks.len()).rev() {
        if let Some(Tok::Star { span, close: true, .. }) = toks.get(i + 2) {
            next[span.len() - 1] = i + 2;
        }
        if let Tok::Star { span, open: true, closer, .. } = &mut toks[i] {
            *closer = next[span.len() - 1];
        }
    }
}

/// The nodes of `toks[from..to]`.
fn build(toks: &[Tok], from: usize, to: usize, labels: &[Tok]) -> Vec<Node> {
    let mut out = Vec::with_capacity(to - from);
    let mut i = from;
    while i < to {
        match toks[i] {
            Tok::Star { span, closer, .. } if closer < to => {
                let inner = build(toks, i + 1, closer, labels);
                out.push(if span.len() == 2 { Node::Strong(inner) } else { Node::Em(inner) });
                i = closer;
            }
            Tok::Star { span, .. } | Tok::Text(span) => out.push(Node::Text(span)),
            Tok::Code(span) => out.push(Node::Code(span)),
            Tok::Link { id, from, to } => out.push(Node::Link { id, label: build(labels, from, to, labels) }),
            Tok::Xref { id } => out.push(Node::Xref { id }),
        }
        i += 1;
    }
    out
}

/// Parse the inline content made of `spans` of `data` (at least one), joined
/// with LF. Links found are appended to `links`.
pub fn parse<'a>(data: &'a [u8], spans: &[Span], links: &mut Vec<LinkFact<'a>>, scratch: &mut Scratch) -> InlineBlock<'a> {
    let Scratch { toks, labels, segs } = scratch;
    toks.clear();
    labels.clear();
    segs.clear();
    let text = if let [span] = spans {
        segs.push((0, span.start));
        Cow::Borrowed(span.of(data))
    } else {
        let mut text = Vec::with_capacity(spans.iter().map(|s| s.len() + 1).sum());
        for (k, s) in spans.iter().enumerate() {
            if k > 0 {
                text.push(b'\n');
            }
            segs.push((text.len(), s.start));
            text.extend_from_slice(s.of(data));
        }
        Cow::Owned(text)
    };
    let mut tk = Tokenizer {
        data,
        text: &text,
        segs,
        links,
        unclosed: Vec::new(),
        paren: Next::default(),
        bad_dest: Next::default(),
        brackets: Next::default(),
        bad_target: Next::default(),
    };
    tk.tokenize(0, text.len(), toks, Some(labels));
    find_closers(toks);
    find_closers(labels);
    let nodes = build(toks, 0, toks.len(), labels);
    InlineBlock { text, nodes }
}

/// Plain text (slugs, table of contents): code spans and cross-reference
/// targets contribute their raw text.
pub fn plain_text(out: &mut Vec<u8>, inl: &InlineBlock, nodes: &[Node], links: &[LinkFact]) {
    for nd in nodes {
        match nd {
            Node::Text(s) | Node::Code(s) => out.extend_from_slice(s.of(&inl.text)),
            Node::Em(c) | Node::Strong(c) | Node::Link { label: c, .. } => plain_text(out, inl, c, links),
            Node::Xref { id } => out.extend_from_slice(links[*id].dest),
        }
    }
}

/// Search text: like plain text, but code spans and cross-references are a
/// single space.
pub fn search_text(out: &mut Vec<u8>, inl: &InlineBlock, nodes: &[Node]) {
    for nd in nodes {
        match nd {
            Node::Text(s) => out.extend_from_slice(s.of(&inl.text)),
            Node::Em(c) | Node::Strong(c) | Node::Link { label: c, .. } => search_text(out, inl, c),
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
            Node::Text(s) => escape_into(out, s.of(&inl.text)),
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
        let inl = parse(src, &[Span::new(0, src.len())], &mut links, &mut Scratch::default());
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
        assert_eq!(html(b"[a](b c) [d](e) [[f g]] [[h]]"), "[a](b c) <a href=\"H\">d</a> [[f g]] <a href=\"H\">T</a>");
        assert_eq!(html(b"[`a](b) `c`"), "<a href=\"H\">`a</a> <code>c</code>");
    }
}
