//! Page facts (spec/m3.md section 3): everything later builds reuse about a
//! page without reparsing it. A reparsed page carries its parsed [`Page`]
//! until its body is rendered; a page loaded from the cache has facts only.
//!
//! Facts borrow what they can from the page's file or the cache file.

use std::borrow::Cow;
use std::cell::RefCell;

use crate::escape::escape_into;
use crate::inline::{LinkFact, LinkView};
use crate::links::Resolved;
use crate::page::Page;
use crate::render::render_blocks;
use crate::terms::TermCount;
use crate::text::{FnvMap, FnvSet};

/// A cross-reference label left open in a rendered body: the label (the
/// target's current, escaped title) goes at byte `pos` of the body HTML.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Slot<'a> {
    pub pos: usize,
    /// Target page path, `content/....md`.
    pub target: &'a [u8],
}

/// A rendered page body with its cross-reference label slots (ascending).
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Body<'a> {
    pub html: Cow<'a, [u8]>,
    pub slots: Vec<Slot<'a>>,
}

#[derive(Debug)]
pub struct Facts<'a> {
    /// Path relative to SRC, `content/....md`.
    pub rel: &'a [u8],
    /// FNV-1a 64 of the source file.
    pub hash: u64,
    pub draft: bool,
    pub title: &'a [u8],
    pub weight: i32,
    pub tags: Vec<&'a [u8]>,
    /// Page template name.
    pub template: &'a [u8],
    /// File offset of the `template:` line, if any.
    pub template_off: Option<usize>,
    /// Published URL and its number of directories (derived from `rel`).
    pub url: Vec<u8>,
    pub depth: usize,
    pub anchors: FnvSet<Cow<'a, [u8]>>,
    /// Rendered table of contents.
    pub toc: Cow<'a, [u8]>,
    /// Outbound links in file offset order.
    pub links: Vec<LinkFact<'a>>,
    /// Distinct search terms with their counts (empty for drafts).
    pub terms: Vec<TermCount>,
    /// Rendered body (published pages once rendered).
    pub body: Option<Body<'a>>,
    /// Hash of the page's output as last written.
    pub out_hash: Option<u64>,
    /// Parsed this build (not taken from the cache).
    pub reparsed: bool,
    /// The parsed page of a reparsed page, until its body is rendered.
    pub page: Option<Page<'a>>,
}

/// URL and directory depth of a page path.
pub fn url_of(rel: &[u8]) -> (Vec<u8>, usize) {
    let stem = &rel[b"content/".len()..rel.len() - 3];
    let mut url = Vec::with_capacity(stem.len() + 5);
    url.extend_from_slice(stem);
    url.extend_from_slice(b".html");
    (url, stem.iter().filter(|&&b| b == b'/').count())
}

impl<'a> Facts<'a> {
    /// Render a reparsed page's body with its resolved links (`resolved`
    /// follows `self.links`); the parsed page is dropped afterwards.
    pub fn render_body(&mut self, resolved: &[Resolved<'a>]) {
        let Some(page) = self.page.take() else { return };
        let lv = BodyLinks { resolved, slots: RefCell::new(Vec::new()) };
        let mut html = Vec::with_capacity(page.source.len() * 2);
        render_blocks(&mut html, page.source, &page.blocks, &lv);
        self.body = Some(Body { html: Cow::Owned(html), slots: lv.slots.into_inner() });
    }
}

struct BodyLinks<'r, 'a> {
    resolved: &'r [Resolved<'a>],
    /// The cross-reference labels so far.
    slots: RefCell<Vec<Slot<'a>>>,
}

impl LinkView for BodyLinks<'_, '_> {
    fn href(&self, id: usize) -> &[u8] {
        &self.resolved[id].href
    }
    fn xref_label(&self, out: &mut Vec<u8>, id: usize) {
        self.slots.borrow_mut().push(Slot { pos: out.len(), target: self.resolved[id].target });
    }
}

/// Append the body with every slot filled with its target's escaped title.
/// `by_rel` maps each published page path to its index in `facts`.
pub fn fill_body(out: &mut Vec<u8>, body: &Body, facts: &[Facts], by_rel: &FnvMap<&[u8], usize>) {
    let mut prev = 0;
    for s in &body.slots {
        out.extend_from_slice(&body.html[prev..s.pos]);
        escape_into(out, facts[by_rel[s.target]].title);
        prev = s.pos;
    }
    out.extend_from_slice(&body.html[prev..]);
}
