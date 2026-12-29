//! Page facts (spec/m3.md section 3): everything later builds reuse about a
//! page without reparsing it. A reparsed page carries its parsed [`Page`]
//! until its body is rendered; a page loaded from the cache has facts only.

use std::cell::RefCell;

use crate::escape::escape_into;
use crate::inline::{LinkFact, LinkView};
use crate::links::Resolved;
use crate::page::Page;
use crate::render::{render_blocks, render_toc};
use crate::text::{FnvMap, FnvSet};

/// A cross-reference label left open in a rendered body: the label (the
/// target's current, escaped title) goes at byte `pos` of the body HTML.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Slot {
    pub pos: usize,
    /// Target page path, `content/....md`.
    pub target: Vec<u8>,
}

/// A rendered page body with its cross-reference label slots (ascending).
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Body {
    pub html: Vec<u8>,
    pub slots: Vec<Slot>,
}

#[derive(Debug)]
pub struct Facts {
    /// Path relative to SRC, `content/....md`.
    pub rel: Vec<u8>,
    /// FNV-1a 64 of the source file.
    pub hash: u64,
    pub draft: bool,
    pub title: Vec<u8>,
    pub weight: i32,
    pub tags: Vec<Vec<u8>>,
    /// Page template name.
    pub template: Vec<u8>,
    /// File offset of the `template:` line, if any.
    pub template_off: Option<usize>,
    /// Published URL and its number of directories (derived from `rel`).
    pub url: Vec<u8>,
    pub depth: usize,
    pub anchors: FnvSet<Vec<u8>>,
    /// Rendered table of contents.
    pub toc: Vec<u8>,
    /// Outbound links in file offset order.
    pub links: Vec<LinkFact>,
    /// Distinct search terms with their counts (empty for drafts).
    pub terms: Vec<(Vec<u8>, u32)>,
    /// Rendered body (published pages once rendered).
    pub body: Option<Body>,
    /// Hash of the page's output as last written.
    pub out_hash: Option<u64>,
    /// Parsed this build (not taken from the cache).
    pub reparsed: bool,
    /// The parsed page of a reparsed page, until its body is rendered.
    pub page: Option<Page>,
    /// For a reparsed page: the parser's link id of each entry of `links`.
    pub link_ids: Vec<usize>,
}

/// URL and directory depth of a page path.
pub fn url_of(rel: &[u8]) -> (Vec<u8>, usize) {
    let stem = &rel[b"content/".len()..rel.len() - 3];
    let mut url = Vec::with_capacity(stem.len() + 5);
    url.extend_from_slice(stem);
    url.extend_from_slice(b".html");
    (url, stem.iter().filter(|&&b| b == b'/').count())
}

impl Facts {
    /// Facts of a freshly parsed page whose file hashes to `hash`.
    pub fn from_page(mut page: Page, hash: u64, template_name: &[u8]) -> Facts {
        let mut toc = Vec::new();
        render_toc(&mut toc, &page.toc);
        let parsed_links = std::mem::take(&mut page.links);
        let mut link_ids: Vec<usize> = (0..parsed_links.len()).collect();
        link_ids.sort_by_key(|&i| parsed_links[i].offset);
        let links = link_ids.iter().map(|&i| parsed_links[i].clone()).collect();
        let terms = if page.draft { Vec::new() } else { std::mem::take(&mut page.terms) };
        Facts {
            rel: std::mem::take(&mut page.rel),
            hash,
            draft: page.draft,
            title: std::mem::take(&mut page.title),
            weight: page.weight,
            tags: std::mem::take(&mut page.tags),
            template: template_name.to_vec(),
            template_off: page.template_off,
            url: std::mem::take(&mut page.url),
            depth: page.depth,
            anchors: std::mem::take(&mut page.anchors),
            toc,
            links,
            terms,
            body: None,
            out_hash: None,
            reparsed: true,
            page: Some(page),
            link_ids,
        }
    }

    /// Render a reparsed page's body with its resolved links (`resolved`
    /// and `target_rels`, the path of each cross-reference target, follow
    /// `self.links`); the parsed page is dropped afterwards.
    pub fn render_body(&mut self, resolved: &[Resolved], target_rels: &[Vec<u8>]) {
        let Some(page) = self.page.take() else { return };
        let mut by_id: Vec<(&Resolved, usize)> = vec![(&DUMMY, 0); self.link_ids.len()];
        for (k, &id) in self.link_ids.iter().enumerate() {
            by_id[id] = (&resolved[k], k);
        }
        let lv = BodyLinks { by_id, slots: RefCell::new(Vec::new()) };
        let mut html = Vec::with_capacity(page.source.len() * 2);
        render_blocks(&mut html, &page.source, &page.blocks, &lv);
        let slots = lv
            .slots
            .into_inner()
            .into_iter()
            .map(|(pos, id)| Slot { pos, target: target_rels[lv.by_id[id].1].clone() })
            .collect();
        self.body = Some(Body { html, slots });
        self.link_ids = Vec::new();
    }
}

static DUMMY: Resolved = Resolved { href: Vec::new(), target: None };

struct BodyLinks<'a> {
    /// Resolution and index in the offset-ordered links, per parser id.
    by_id: Vec<(&'a Resolved, usize)>,
    /// (byte position, link id) of each cross-reference label.
    slots: RefCell<Vec<(usize, usize)>>,
}

impl LinkView for BodyLinks<'_> {
    fn href(&self, id: usize) -> &[u8] {
        &self.by_id[id].0.href
    }
    fn xref_label(&self, out: &mut Vec<u8>, id: usize) {
        self.slots.borrow_mut().push((out.len(), id));
    }
}

/// The body with every slot filled with its target's escaped title.
/// `by_rel` maps each published page path to its index in `facts`.
pub fn fill_body(body: &Body, facts: &[Facts], by_rel: &FnvMap<&[u8], usize>) -> Vec<u8> {
    let mut out = Vec::with_capacity(body.html.len() + body.slots.len() * 16);
    let mut prev = 0;
    for s in &body.slots {
        out.extend_from_slice(&body.html[prev..s.pos]);
        escape_into(&mut out, &facts[by_rel[&s.target[..]]].title);
        prev = s.pos;
    }
    out.extend_from_slice(&body.html[prev..]);
    out
}

/// Old/new term counts of one page as a map (for `terms_changed`).
pub fn term_map(terms: &[(Vec<u8>, u32)]) -> FnvMap<&[u8], u32> {
    terms.iter().map(|(t, c)| (&t[..], *c)).collect()
}
