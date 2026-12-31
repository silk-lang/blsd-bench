//! Block parser (spec/m2.md section 4): body lines to a block tree.
//!
//! Lines are spans of the page bytes. A container's content line is a
//! suffix of its source line (the container only removes a prefix), so the
//! span start is always the original file offset.

use crate::diag::{Category, Result, SiteError};
use crate::inline::{self, InlineBlock, LinkFact, Scratch};
use crate::text::{indent_of, is_blank, is_ws, trim_end, trim_span, Span};

pub const MAX_DEPTH: usize = 8;

#[derive(Clone, Debug)]
pub enum Block<'a> {
    /// `slug` is filled in when the page's anchors are derived.
    Heading { level: u8, inl: InlineBlock<'a>, slug: Vec<u8> },
    Para(InlineBlock<'a>),
    /// `lang` is a span of the page bytes (possibly empty).
    Code { lang: Span, lines: Vec<Span> },
    Quote(Vec<Block<'a>>),
    List { ordered: bool, start: u32, items: Vec<Vec<Block<'a>>> },
}

fn fence_of(t: &[u8]) -> usize {
    let n = t.iter().take_while(|&&b| b == b'`').count();
    if n >= 3 {
        n
    } else {
        0
    }
}

/// Level and trimmed text span of a heading line.
fn heading_of(data: &[u8], s: Span) -> Option<(u8, Span)> {
    let t = s.of(data);
    let n = t.iter().take_while(|&&b| b == b'#').count();
    if (1..=6).contains(&n) && (n == t.len() || is_ws(t[n])) {
        Some((n as u8, trim_span(data, Span::new(s.start + n, s.end))))
    } else {
        None
    }
}

struct Marker {
    indent: usize,
    ordered: bool,
    number: u32,
    /// Content column C = I + M + 1.
    column: usize,
}

fn list_marker(t: &[u8]) -> Option<Marker> {
    let indent = indent_of(t);
    let rest = &t[indent..];
    let first = *rest.first()?;
    let (m, ordered, number) = if first == b'-' || first == b'*' {
        (1, false, 0)
    } else {
        let d = rest.iter().take(9).take_while(|b| b.is_ascii_digit()).count();
        if d == 0 || d >= rest.len() || rest[d] != b'.' {
            return None;
        }
        let num = rest[..d].iter().fold(0u32, |a, &c| a * 10 + (c - b'0') as u32);
        (d + 1, true, num)
    };
    if rest.len() > m && rest[m] != b' ' {
        return None;
    }
    Some(Marker { indent, ordered, number, column: indent + m + 1 })
}

fn is_block_start(data: &[u8], s: Span) -> bool {
    let t = s.of(data);
    fence_of(t) > 0 || heading_of(data, s).is_some() || t.first() == Some(&b'>') || list_marker(t).is_some()
}

/// First word of a fence info string. The reference splits with Python's
/// `bytes.split()`, i.e. at ASCII whitespace (space, tab, LF, CR, VT, FF).
fn first_word(data: &[u8], info: Span) -> Span {
    let ws = |c: u8| matches!(c, b' ' | b'\t' | b'\n' | b'\r' | 0x0b | 0x0c);
    let t = info.of(data);
    let a = t.iter().take_while(|&&c| ws(c)).count();
    let len = t[a..].iter().take_while(|&&c| !ws(c)).count();
    Span::new(info.start + a, info.start + a + len)
}

struct Parser<'a> {
    data: &'a [u8],
    path: &'a [u8],
    links: Vec<LinkFact<'a>>,
    /// The lines of the current paragraph.
    segs: Vec<Span>,
    scratch: Scratch,
}

/// The blocks of the page `path` with its lines `lines`, and its links.
pub fn parse<'a>(data: &'a [u8], path: &'a [u8], lines: &[Span]) -> Result<(Vec<Block<'a>>, Vec<LinkFact<'a>>)> {
    let mut p = Parser { data, path, links: Vec::new(), segs: Vec::new(), scratch: Scratch::default() };
    let blocks = p.parse(lines, 0)?;
    Ok((blocks, p.links))
}

impl<'a> Parser<'a> {
    fn err<T>(&self, c: Category, off: usize) -> Result<T> {
        Err(SiteError::new(c, self.path, off))
    }

    fn blank(&self, s: Span) -> bool {
        is_blank(self.data, s)
    }

    fn parse(&mut self, lines: &[Span], depth: usize) -> Result<Vec<Block<'a>>> {
        let data = self.data;
        let n = lines.len();
        let mut blocks = Vec::new();
        let mut i = 0;
        while i < n {
            let line = lines[i];
            let t = line.of(data);
            if self.blank(line) {
                i += 1;
                continue;
            }
            let ft = fence_of(t);
            if ft > 0 {
                let mut j = i + 1;
                while j < n {
                    let cl = trim_end(lines[j].of(data));
                    if cl.len() >= ft && cl.iter().all(|&b| b == b'`') {
                        break;
                    }
                    j += 1;
                }
                if j >= n {
                    return self.err(Category::UnclosedFence, line.start);
                }
                let info = trim_span(data, Span::new(line.start + ft, line.end));
                blocks.push(Block::Code { lang: first_word(data, info), lines: lines[i + 1..j].to_vec() });
                i = j + 1;
                continue;
            }
            if let Some((level, text)) = heading_of(data, line) {
                let inl = inline::parse(data, &[text], &mut self.links, &mut self.scratch);
                blocks.push(Block::Heading { level, inl, slug: Vec::new() });
                i += 1;
                continue;
            }
            if t[0] == b'>' {
                if depth + 1 > MAX_DEPTH {
                    return self.err(Category::TooDeep, line.start);
                }
                let mut sub = Vec::new();
                while i < n && lines[i].of(data).first() == Some(&b'>') {
                    let l = lines[i];
                    let cut = if l.of(data).starts_with(b"> ") { 2 } else { 1 };
                    sub.push(Span::new(l.start + cut, l.end));
                    i += 1;
                }
                blocks.push(Block::Quote(self.parse(&sub, depth + 1)?));
                continue;
            }
            if let Some(first) = list_marker(t) {
                if depth + 1 > MAX_DEPTH {
                    return self.err(Category::TooDeep, line.start);
                }
                let mut items = Vec::new();
                let mut content = Vec::new();
                loop {
                    let l = lines[i];
                    let c = list_marker(l.of(data)).map(|m| m.column).unwrap_or(0);
                    content.clear();
                    content.push(Span::new((l.start + c).min(l.end), l.end));
                    let mut j = i + 1;
                    while j < n {
                        let lj = lines[j];
                        if self.blank(lj) {
                            let mut k = j;
                            while k < n && self.blank(lines[k]) {
                                k += 1;
                            }
                            if k < n && indent_of(lines[k].of(data)) >= c {
                                for &b in &lines[j..k] {
                                    content.push(Span::new((b.start + c).min(b.end), b.end));
                                }
                                j = k;
                                continue;
                            }
                            break;
                        }
                        if indent_of(lj.of(data)) >= c {
                            content.push(Span::new(lj.start + c, lj.end));
                            j += 1;
                            continue;
                        }
                        break;
                    }
                    items.push(self.parse(&content, depth + 1)?);
                    let mut k = j;
                    while k < n && self.blank(lines[k]) {
                        k += 1;
                    }
                    let cont = k < n
                        && list_marker(lines[k].of(data)).is_some_and(|m| m.indent == first.indent && m.ordered == first.ordered);
                    if cont {
                        i = k;
                        continue;
                    }
                    i = j;
                    break;
                }
                blocks.push(Block::List { ordered: first.ordered, start: first.number, items });
                continue;
            }
            self.segs.clear();
            while i < n {
                let l = lines[i];
                if self.blank(l) || (!self.segs.is_empty() && is_block_start(data, l)) {
                    break;
                }
                self.segs.push(trim_span(data, l));
                i += 1;
            }
            blocks.push(Block::Para(inline::parse(data, &self.segs, &mut self.links, &mut self.scratch)));
        }
        Ok(blocks)
    }
}
