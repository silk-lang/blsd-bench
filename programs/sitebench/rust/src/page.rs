//! Per-page phase: validate, parse into a block tree and derive the page
//! facts (title, weight, tags, draft, template, anchors, table of contents,
//! outbound links, term counts). Everything global is computed later from
//! these facts without reparsing.

use std::borrow::Cow;

use crate::blocks::{self, Block};
use crate::diag::{Category, Result, SiteError};
use crate::facts::{url_of, Facts};
use crate::frontmatter;
use crate::inline::{self, InlineBlock, LinkFact};
use crate::render::{close_toc, toc_entry};
use crate::slug::slug_into;
use crate::template::Templates;
use crate::terms::{TermCount, Vocabulary};
use crate::text::{is_name, push_int, split_lines, FnvMap, FnvSet};

/// What a parsed page still needs for its body.
#[derive(Debug)]
pub struct Page<'a> {
    /// The page's file bytes (code blocks are spans of it).
    pub source: &'a [u8],
    pub blocks: Vec<Block<'a>>,
}

/// Every directory name and the file name without `.md` match `[a-z0-9_-]+`.
pub fn valid_page_path(rel: &[u8]) -> bool {
    rel[b"content/".len()..rel.len() - 3].split(|&b| b == b'/').all(is_name)
}

/// Visit every heading and paragraph in document order.
pub fn each_inline(blocks: &[Block], f: &mut dyn FnMut(&InlineBlock)) {
    for b in blocks {
        match b {
            Block::Heading { inl, .. } | Block::Para(inl) => f(inl),
            Block::Code { .. } => {}
            Block::Quote(children) => each_inline(children, f),
            Block::List { items, .. } => {
                for item in items {
                    each_inline(item, f);
                }
            }
        }
    }
}

#[derive(Default)]
struct Anchors<'a> {
    used: FnvSet<Cow<'a, [u8]>>,
    /// Next suffix to try per base slug (suffixes below it are taken).
    next_suffix: FnvMap<Vec<u8>, usize>,
    /// The table of contents so far.
    toc: Vec<u8>,
    /// The plain text of the current heading.
    plain: Vec<u8>,
}

impl Anchors<'_> {
    fn assign(&mut self, blocks: &mut [Block], links: &[LinkFact]) {
        for b in blocks {
            match b {
                Block::Heading { level, inl, slug } => {
                    self.plain.clear();
                    inline::plain_text(&mut self.plain, inl, &inl.nodes, links);
                    let mut s = Vec::with_capacity(self.plain.len() + 8);
                    slug_into(&mut s, &self.plain);
                    if self.used.contains(&s[..]) {
                        let base = s.len();
                        let k = self.next_suffix.entry(s.clone()).or_insert(2);
                        loop {
                            s.truncate(base);
                            s.push(b'-');
                            push_int(&mut s, *k as i64);
                            *k += 1;
                            if !self.used.contains(&s[..]) {
                                break;
                            }
                        }
                    }
                    self.used.insert(Cow::Owned(s.clone()));
                    if *level == 2 || *level == 3 {
                        toc_entry(&mut self.toc, *level, &s, &self.plain);
                    }
                    *slug = s;
                }
                Block::Quote(children) => self.assign(children, links),
                Block::List { items, .. } => {
                    for item in items {
                        self.assign(item, links);
                    }
                }
                _ => {}
            }
        }
    }
}

/// For each byte, the one that stands for it in a word: letters in lower case,
/// digits and all bytes of other characters. Zero ends a word.
const WORD_BYTE: [u8; 256] = {
    let mut table = [0; 256];
    let mut c = 0;
    while c < 256 {
        let b = c as u8;
        if b.is_ascii_alphanumeric() || b >= 0x80 {
            table[c] = b.to_ascii_lowercase();
        }
        c += 1;
    }
    table
};

fn count_terms(blocks: &[Block], vocabulary: &mut Vocabulary) -> Vec<TermCount> {
    let mut terms = Vec::new();
    let mut text = Vec::new();
    each_inline(blocks, &mut |inl| {
        text.clear();
        inline::search_text(&mut text, inl, &inl.nodes);
        for c in &mut text {
            *c = WORD_BYTE[*c as usize];
        }
        for word in text.split(|&c| c == 0) {
            if word.len() >= 2 {
                vocabulary.count(&mut terms, word);
            }
        }
    });
    terms
}

/// Validate and parse one page (all checks of spec section 10 step 4). Its
/// file has the bytes `source`, which hash to `hash`.
pub fn parse_page<'a>(
    rel: &'a [u8],
    source: &'a [u8],
    hash: u64,
    tpls: &Templates,
    vocabulary: &mut Vocabulary,
) -> Result<Facts<'a>> {
    let text = std::str::from_utf8(source).map_err(|e| SiteError::new(Category::BadUtf8, rel, e.valid_up_to()))?;
    let lines = split_lines(text);
    let fm = frontmatter::parse(source, &lines, rel, &|v| tpls.is_page_template(v))?;
    let (mut blocks, links) = blocks::parse(source, rel, &lines[fm.body_line..])?;

    let mut anchors = Anchors::default();
    anchors.assign(&mut blocks, &links);
    close_toc(&mut anchors.toc);
    let terms = if fm.draft { Vec::new() } else { count_terms(&blocks, vocabulary) };

    let (url, depth) = url_of(rel);
    Ok(Facts {
        rel,
        hash,
        draft: fm.draft,
        title: fm.title,
        weight: fm.weight,
        tags: fm.tags,
        template: fm.template,
        template_off: fm.template_off,
        url,
        depth,
        anchors: anchors.used,
        toc: Cow::Owned(anchors.toc),
        links,
        terms,
        body: None,
        out_hash: None,
        reparsed: true,
        page: Some(Page { source, blocks }),
    })
}
