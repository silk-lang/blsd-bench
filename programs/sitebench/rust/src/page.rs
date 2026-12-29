//! Per-page phase: validate, parse into a block tree and derive the page
//! facts (title, weight, tags, draft, template, anchors, table of contents,
//! outbound links, term counts). Everything global is computed later from
//! these facts without reparsing.

use crate::blocks::{Block, Parser};
use crate::diag::{Category, Result, SiteError};
use crate::frontmatter;
use crate::inline::{self, InlineBlock, LinkFact};
use crate::slug::slug_into;
use crate::template::Templates;
use crate::text::{invalid_utf8_offset, is_name, push_int, split_lines, FnvMap, FnvSet};

#[derive(Clone, Debug)]
pub struct TocEntry {
    pub level: u8,
    pub slug: Vec<u8>,
    pub plain: Vec<u8>,
}

#[derive(Clone, Debug)]
pub struct Page {
    /// Path relative to SRC, `content/....md`.
    pub rel: Vec<u8>,
    /// The page's file bytes (code blocks are spans of it).
    pub source: Vec<u8>,
    /// Published URL, `....html`.
    pub url: Vec<u8>,
    /// Number of directories in `url`.
    pub depth: usize,
    pub title: Vec<u8>,
    pub weight: i32,
    pub tags: Vec<Vec<u8>>,
    pub draft: bool,
    /// Index into [`Templates::list`].
    pub template: usize,
    /// File offset of the `template:` front matter line, if any.
    pub template_off: Option<usize>,
    pub blocks: Vec<Block>,
    pub anchors: FnvSet<Vec<u8>>,
    pub toc: Vec<TocEntry>,
    /// Outbound links and cross-references; node ids index this list.
    pub links: Vec<LinkFact>,
    /// Distinct search terms with their counts (unordered).
    pub terms: Vec<(Vec<u8>, u32)>,
}

/// Every directory name and the file name without `.md` match `[a-z0-9_-]+`.
pub fn valid_page_path(rel: &[u8]) -> bool {
    rel[b"content/".len()..rel.len() - 3].split(|&b| b == b'/').all(is_name)
}

/// Visit every heading and paragraph in document order.
pub fn each_inline<'b>(blocks: &'b [Block], f: &mut dyn FnMut(&'b InlineBlock)) {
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

struct Anchors {
    used: FnvSet<Vec<u8>>,
    /// Next suffix to try per base slug (suffixes below it are taken).
    next_suffix: FnvMap<Vec<u8>, usize>,
    toc: Vec<TocEntry>,
}

impl Anchors {
    fn assign(&mut self, blocks: &mut [Block], links: &[LinkFact]) {
        for b in blocks {
            match b {
                Block::Heading { level, inl, slug } => {
                    let mut plain = Vec::new();
                    inline::plain_text(&mut plain, inl, &inl.nodes, links);
                    let mut base = Vec::new();
                    slug_into(&mut base, &plain);
                    let mut s = base.clone();
                    if self.used.contains(&s) {
                        let k = self.next_suffix.entry(base.clone()).or_insert(2);
                        loop {
                            s.truncate(base.len());
                            s.push(b'-');
                            push_int(&mut s, *k as i64);
                            *k += 1;
                            if !self.used.contains(&s) {
                                break;
                            }
                        }
                    }
                    self.used.insert(s.clone());
                    if *level == 2 || *level == 3 {
                        self.toc.push(TocEntry { level: *level, slug: s.clone(), plain });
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

fn is_word_byte(c: u8) -> bool {
    c.is_ascii_alphanumeric() || c >= 0x80
}

fn count_terms(blocks: &[Block]) -> Vec<(Vec<u8>, u32)> {
    let mut counts: FnvMap<Vec<u8>, u32> = FnvMap::default();
    let mut text = Vec::new();
    let mut word = Vec::new();
    each_inline(blocks, &mut |inl| {
        text.clear();
        inline::search_text(&mut text, &inl.nodes);
        text.push(b' ');
        for &c in &text {
            if is_word_byte(c) {
                word.push(c.to_ascii_lowercase());
                continue;
            }
            if word.len() >= 2 {
                match counts.get_mut(&word) {
                    Some(n) => *n += 1,
                    None => {
                        counts.insert(word.clone(), 1);
                    }
                }
            }
            word.clear();
        }
    });
    counts.into_iter().collect()
}

/// Validate and parse one page (all checks of spec section 10 step 4).
pub fn parse_page(rel: Vec<u8>, source: Vec<u8>, tpls: &Templates) -> Result<Page> {
    let data = &source[..];
    if let Some(off) = invalid_utf8_offset(data) {
        return Err(SiteError::new(Category::BadUtf8, &rel, off));
    }
    let lines = split_lines(data);
    let fm = frontmatter::parse(data, &lines, &rel, &|v| tpls.is_page_template(v))?;
    let mut links = Vec::new();
    let mut blocks = Parser { data, path: &rel, links: &mut links }.parse(&lines[fm.body_line..], 0)?;

    let mut anchors = Anchors { used: FnvSet::default(), next_suffix: FnvMap::default(), toc: Vec::new() };
    anchors.assign(&mut blocks, &links);
    let terms = count_terms(&blocks);

    let stem = &rel[b"content/".len()..rel.len() - 3];
    let mut url = stem.to_vec();
    url.extend_from_slice(b".html");
    let depth = stem.iter().filter(|&&b| b == b'/').count();
    let template = tpls.index(&fm.template).expect("validated template");
    Ok(Page {
        rel,
        source,
        url,
        depth,
        title: fm.title,
        weight: fm.weight,
        tags: fm.tags,
        draft: fm.draft,
        template,
        template_off: fm.template_off,
        blocks,
        anchors: anchors.used,
        toc: anchors.toc,
        links,
        terms,
    })
}
