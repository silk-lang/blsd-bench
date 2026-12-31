//! Build orchestration, in explicit phases (spec/m3.md):
//!
//! 1. inputs check, cache load (incremental mode), `site.conf`, templates
//!    (parsed and checked once);
//! 2. per page, in path order: read and hash; an unchanged page takes its
//!    facts from the cache, every other page is parsed ([`page::parse_page`]);
//! 3. output collisions, then link resolution of every published page from
//!    facts, and the bodies of the parsed ones (no file under OUT or CACHE
//!    is touched before all inputs are known to be good);
//! 4. render the published pages that need it (section 5), with bodies
//!    whose cross-reference labels are filled from current titles, and write
//!    each one if it changed;
//! 5. navigation, search index and sitemap from page facts;
//! 6. delete stale outputs, then save the cache.

use std::cell::OnceCell;
use std::os::unix::ffi::OsStrExt;
use std::path::{Path, PathBuf};

use crate::cache;
use crate::config::{self, Config};
use crate::diag::{Category, Result, SiteError};
use crate::discover;
use crate::escape::{json_string_into, xml_escape_into};
use crate::facts::{fill_body, Facts};
use crate::links;
use crate::page;
use crate::stats::Stats;
use crate::template::{self, Scope, TNode, Templates, Val};
use crate::terms::{Changes, Vocabulary};
use crate::text::{fnv1a64, invalid_utf8_offset, is_name, push_int, FnvMap, FnvSet};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    Full,
    Incremental,
}

#[derive(Clone, Debug)]
pub struct Options {
    pub src: PathBuf,
    pub out: PathBuf,
    pub cache: PathBuf,
    pub mode: Mode,
}

const RESERVED: [&[u8]; 3] = [b"nav.html", b"search.json", b"sitemap.xml"];

fn io_err(path: &[u8]) -> SiteError {
    SiteError::new(Category::Io, path, 0)
}

fn path_bytes(p: &Path) -> &[u8] {
    p.as_os_str().as_bytes()
}

fn read_input(src: &Path, rel: &[u8], stats: &mut Stats) -> Result<Vec<u8>> {
    let data = discover::read_whole(&discover::join(src, rel)).map_err(|_| io_err(rel))?;
    stats.files_discovered += 1;
    stats.bytes_read += data.len() as u64;
    Ok(data)
}

/// Phase 1: required inputs and site settings.
fn check_inputs(src: &Path) -> Result<()> {
    if !discover::is_file_nofollow(&src.join("site.conf")) {
        return Err(SiteError::new(Category::MissingInput, config::PATH, 0));
    }
    if !discover::is_dir_nofollow(&src.join("content")) {
        return Err(SiteError::new(Category::MissingInput, b"content", 0));
    }
    for t in [&b"templates/page.html"[..], b"templates/nav.html"] {
        if !discover::is_file_nofollow(&discover::join(src, t)) {
            return Err(SiteError::new(Category::MissingInput, t, 0));
        }
    }
    Ok(())
}

/// Phase 1: parse every template in name order, then check them.
fn load_templates(src: &Path, stats: &mut Stats) -> Result<Templates> {
    let names = discover::list_templates(&src.join("templates")).map_err(|_| io_err(b"templates"))?;
    let mut list = Vec::with_capacity(names.len());
    for fname in names {
        let mut rel = b"templates/".to_vec();
        rel.extend_from_slice(&fname);
        let stem = &fname[..fname.len() - 5];
        if !is_name(stem) {
            return Err(SiteError::new(Category::BadPath, &rel, 0));
        }
        let data = read_input(src, &rel, stats)?;
        if let Some(off) = invalid_utf8_offset(&data) {
            return Err(SiteError::new(Category::BadUtf8, &rel, off));
        }
        list.push(template::parse(data, stem.to_vec(), rel)?);
    }
    let tpls = Templates::new(list);
    tpls.check()?;
    Ok(tpls)
}

fn tag_scopes<'a>(tags: &[&'a [u8]]) -> Vec<Scope<'a>> {
    tags.iter().map(|t| Scope { fields: vec![(&b"name"[..], Val::Str(t))] }).collect()
}

fn decimal(n: i64) -> Vec<u8> {
    let mut v = Vec::new();
    push_int(&mut v, n);
    v
}

/// Phase 4: append one published page through its template; `body` is filled.
fn render_page(out: &mut Vec<u8>, tpls: &Templates, conf: &Config, f: &Facts, body: &[u8]) {
    let root = b"../".repeat(f.depth);
    let weight = decimal(f.weight as i64);
    let tags = tag_scopes(&f.tags);
    let scope = Scope {
        fields: vec![
            (b"site_title", Val::Str(&conf.title)),
            (b"base_url", Val::Str(&conf.base_url)),
            (b"root", Val::Str(&root)),
            (b"url", Val::Str(&f.url)),
            (b"title", Val::Str(f.title)),
            (b"weight", Val::Str(&weight)),
            (b"body", Val::Frag(body)),
            (b"toc", Val::Frag(&f.toc)),
            (b"tags", Val::List(&tags)),
        ],
    };
    let ti = tpls.index(f.template).expect("page template checked");
    tpls.render(ti, &scope, out);
}

/// Phase 5: `nav.html` from page facts (published pages by weight, URL).
fn render_nav(tpls: &Templates, conf: &Config, pages: &[Facts], published: &[usize]) -> Vec<u8> {
    let mut order = published.to_vec();
    order.sort_by(|&a, &b| (pages[a].weight, &pages[a].url).cmp(&(pages[b].weight, &pages[b].url)));
    let numbers: Vec<(Vec<u8>, Vec<u8>)> =
        order.iter().map(|&i| (decimal(pages[i].depth as i64), decimal(pages[i].weight as i64))).collect();
    let tags: Vec<Vec<Scope>> = order.iter().map(|&i| tag_scopes(&pages[i].tags)).collect();
    let items: Vec<Scope> = order
        .iter()
        .enumerate()
        .map(|(k, &i)| Scope {
            fields: vec![
                (&b"title"[..], Val::Str(pages[i].title)),
                (b"url", Val::Str(&pages[i].url)),
                (b"depth", Val::Str(&numbers[k].0)),
                (b"weight", Val::Str(&numbers[k].1)),
                (b"tags", Val::List(&tags[k])),
            ],
        })
        .collect();
    let scope = Scope {
        fields: vec![
            (b"site_title", Val::Str(&conf.title)),
            (b"base_url", Val::Str(&conf.base_url)),
            (b"root", Val::Str(b"")),
            (b"pages", Val::List(&items)),
        ],
    };
    let nav = tpls.index(b"nav").expect("nav template checked");
    let mut out = Vec::new();
    tpls.render(nav, &scope, &mut out);
    out
}

/// Phase 5: `search.json` from per-page term counts. `by_url` is the
/// published pages sorted by URL, and `words` are all words by number.
/// Returns the file and the term count.
fn render_search(pages: &[Facts], by_url: &[usize], words: &[&[u8]]) -> (Vec<u8>, u64) {
    // The postings (page and count) of word `w` are those from `ends[w - 1]`
    // to `ends[w]`; while they are filled in, `ends[w]` is the next free one.
    let mut ends = vec![0usize; words.len() + 1];
    for t in by_url.iter().flat_map(|&i| &pages[i].terms) {
        ends[t.word as usize + 1] += 1;
    }
    for w in 1..ends.len() {
        ends[w] += ends[w - 1];
    }
    let mut postings = vec![(0u32, 0u32); ends[words.len()]];
    for (num, &i) in by_url.iter().enumerate() {
        for t in &pages[i].terms {
            let next = &mut ends[t.word as usize];
            postings[*next] = (num as u32, t.count);
            *next += 1;
        }
    }
    let posts_of = |w: usize| &postings[if w == 0 { 0 } else { ends[w - 1] }..ends[w]];
    let mut terms: Vec<usize> = (0..words.len()).filter(|&w| !posts_of(w).is_empty()).collect();
    terms.sort_unstable_by_key(|&w| words[w]);
    let mut out = Vec::new();
    out.extend_from_slice(b"{\"pages\":[\n");
    for (k, &i) in by_url.iter().enumerate() {
        if k > 0 {
            out.extend_from_slice(b",\n");
        }
        out.extend_from_slice(b"{\"url\":");
        json_string_into(&mut out, &pages[i].url);
        out.extend_from_slice(b",\"title\":");
        json_string_into(&mut out, pages[i].title);
        out.push(b'}');
    }
    out.extend_from_slice(b"\n],\"terms\":[\n");
    for (k, &w) in terms.iter().enumerate() {
        if k > 0 {
            out.extend_from_slice(b",\n");
        }
        out.push(b'[');
        json_string_into(&mut out, words[w]);
        out.extend_from_slice(b",[");
        for (j, &(p, c)) in posts_of(w).iter().enumerate() {
            if j > 0 {
                out.push(b',');
            }
            out.push(b'[');
            push_int(&mut out, p as i64);
            out.push(b',');
            push_int(&mut out, c as i64);
            out.push(b']');
        }
        out.extend_from_slice(b"]]");
    }
    out.extend_from_slice(b"\n]}\n");
    (out, terms.len() as u64)
}

/// Phase 5: `sitemap.xml`.
fn render_sitemap(conf: &Config, pages: &[Facts], by_url: &[usize]) -> Vec<u8> {
    let mut out = Vec::new();
    out.extend_from_slice(b"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    out.extend_from_slice(b"<urlset xmlns=\"http://www.sitemaps.org/schemas/sitemap/0.9\">\n");
    let mut loc = Vec::new();
    for &i in by_url {
        loc.clear();
        loc.extend_from_slice(&conf.base_url);
        loc.extend_from_slice(&pages[i].url);
        out.extend_from_slice(b"<url><loc>");
        xml_escape_into(&mut out, &loc);
        out.extend_from_slice(b"</loc></url>\n");
    }
    out.extend_from_slice(b"</urlset>\n");
    out
}

/// Whether template `ti`'s closure (itself plus every template reachable
/// through partials, in any branch) contains a changed template.
fn closure_changed(tpls: &Templates, ti: usize, changed: &[bool]) -> bool {
    let mut seen = vec![false; tpls.list.len()];
    let mut todo = vec![ti];
    let mut stack: Vec<&TNode> = Vec::new();
    while let Some(t) = todo.pop() {
        if seen[t] {
            continue;
        }
        seen[t] = true;
        if changed[t] {
            return true;
        }
        stack.extend(tpls.list[t].nodes.iter());
        while let Some(nd) = stack.pop() {
            match nd {
                TNode::Partial { target: Some(p), .. } => todo.push(*p),
                TNode::If { then, els, .. } => {
                    stack.extend(then.iter());
                    stack.extend(els.iter());
                }
                TNode::Each { body, .. } => stack.extend(body.iter()),
                _ => {}
            }
        }
    }
    false
}

/// Where outputs go, and what the last build wrote there.
struct Outputs<'a> {
    out: &'a Path,
    /// Hashes by path; `None` without a usable cache.
    old: Option<&'a FnvMap<&'a [u8], u64>>,
    /// Folders under OUT that are known to exist.
    folders: FnvSet<Vec<u8>>,
}

impl Outputs<'_> {
    /// Whether the file is there; only asked if there is a cache.
    fn is_there(&self, rel: &[u8]) -> bool {
        discover::is_file_nofollow(&discover::join(self.out, rel))
    }

    /// Write an output unless the file has these bytes. Returns their hash.
    fn put(&mut self, rel: &[u8], data: &[u8], stats: &mut Stats) -> Result<u64> {
        let hash = fnv1a64(data);
        if self.old.is_some_and(|m| m.get(rel) == Some(&hash)) && self.is_there(rel) {
            return Ok(hash);
        }
        let dest = discover::join(self.out, rel);
        let failed = |_| io_err(path_bytes(&dest));
        let folder = rel.iter().rposition(|&b| b == b'/').map_or(&b""[..], |i| &rel[..i]);
        if !folder.is_empty() && !self.folders.contains(folder) {
            discover::ensure_dir(&discover::join(self.out, folder)).map_err(failed)?;
            self.folders.insert(folder.to_vec());
        }
        std::fs::write(&dest, data).map_err(failed)?;
        stats.outputs_written += 1;
        Ok(hash)
    }
}

pub fn build(o: &Options) -> Result<Stats> {
    let mut stats = Stats::default();
    let src = &o.src;
    let out_arg = path_bytes(&o.out);
    let mut vocabulary = Vocabulary::default();

    // Phase 1: inputs, cache, settings, templates.
    check_inputs(src)?;
    let cache_file = match o.mode {
        Mode::Incremental => cache::read(&o.cache),
        Mode::Full => None,
    };
    let mut old = cache_file.as_deref().and_then(|data| cache::decode(data, out_arg, &mut vocabulary));
    stats.cache_used = old.is_some() as u64;
    let cdata = read_input(src, config::PATH, &mut stats)?;
    let conf = config::parse(&cdata)?;
    let conf_hash = fnv1a64(&cdata);
    let tpls = load_templates(src, &mut stats)?;
    let tpl_hashes: Vec<u64> = tpls.list.iter().map(|t| fnv1a64(&t.source)).collect();

    // Phase 2: pages, in path order; unchanged pages come from the cache.
    // The facts of the others borrow from their files in `sources`.
    let paths = discover::discover_pages(src).map_err(|_| io_err(b"content"))?;
    let sources: Vec<OnceCell<Vec<u8>>> = vec![OnceCell::new(); paths.len()];
    let mut facts: Vec<Facts> = Vec::with_capacity(paths.len());
    for (rel, source) in paths.iter().zip(&sources) {
        if !page::valid_page_path(rel) {
            return Err(SiteError::new(Category::BadPath, rel, 0));
        }
        let data = read_input(src, rel, &mut stats)?;
        let h = fnv1a64(&data);
        let cached = match &mut old {
            Some(c) if c.pages.get(&rel[..]).is_some_and(|f| f.hash == h) => c.pages.remove(&rel[..]),
            _ => None,
        };
        let f = match cached {
            Some(f) => {
                if let Some(off) = f.template_off {
                    if !tpls.is_page_template(f.template) {
                        return Err(SiteError::new(Category::BadValue, rel, off));
                    }
                }
                f
            }
            None => {
                let f = page::parse_page(rel, source.get_or_init(|| data), h, &tpls, &mut vocabulary)?;
                stats.pages_parsed += 1;
                f
            }
        };
        facts.push(f);
    }
    let old = old; // from here on only looked at

    // Phase 3: collisions and links, published pages in path order.
    let published: Vec<usize> = (0..facts.len()).filter(|&i| !facts[i].draft).collect();
    for &i in &published {
        if RESERVED.contains(&&facts[i].url[..]) {
            return Err(SiteError::new(Category::OutputCollision, facts[i].rel, 0));
        }
    }
    let by_rel: FnvMap<&[u8], usize> = published.iter().map(|&i| (facts[i].rel, i)).collect();
    let mut resolved = Vec::new();
    for &i in &published {
        stats.links_resolved += links::resolve(&facts, i, &by_rel, &mut resolved)?;
        facts[i].render_body(&resolved);
    }

    // Phase 4: render and write what must be rendered (spec/m3.md section 5).
    discover::ensure_dir(&o.out).map_err(|_| io_err(out_arg))?;
    let changed_tpl: Vec<bool> = match &old {
        Some(c) => tpls.list.iter().zip(&tpl_hashes).map(|(t, h)| c.templates.get(&t.name[..]) != Some(h)).collect(),
        None => vec![true; tpls.list.len()],
    };
    let conf_changed = old.as_ref().is_none_or(|c| c.conf_hash != conf_hash);
    let title_changed: Vec<bool> = facts
        .iter()
        .map(|f| match old.as_ref().and_then(|c| c.pages.get(f.rel)) {
            Some(c) => !f.draft && !c.draft && c.title != f.title,
            None => false,
        })
        .collect();
    let mut closure_memo: Vec<Option<bool>> = vec![None; tpls.list.len()];
    let mut outputs = Outputs { out: &o.out, old: old.as_ref().map(|c| &c.outputs), folders: FnvSet::default() };
    let (mut filled, mut html) = (Vec::new(), Vec::new());
    for &i in &published {
        let f = &facts[i];
        let body = f.body.as_ref().expect("published page has a body");
        let ti = tpls.index(f.template).expect("page template checked");
        let need = old.is_none()
            || f.reparsed
            || conf_changed
            || *closure_memo[ti].get_or_insert_with(|| closure_changed(&tpls, ti, &changed_tpl))
            || body.slots.iter().any(|s| by_rel.get(s.target).is_some_and(|&t| title_changed[t]))
            || f.out_hash.is_none()
            || !outputs.is_there(&f.url);
        if !need {
            continue;
        }
        filled.clear();
        fill_body(&mut filled, body, &facts, &by_rel);
        html.clear();
        render_page(&mut html, &tpls, &conf, f, &filled);
        stats.pages_rendered += 1;
        facts[i].out_hash = Some(outputs.put(&f.url, &html, &mut stats)?);
    }

    // Phase 5: global outputs, always recomputed from facts.
    let words = vocabulary.words();
    let mut by_url = published.clone();
    by_url.sort_by(|&a, &b| facts[a].url.cmp(&facts[b].url));
    let (search, nterms) = render_search(&facts, &by_url, &words);
    stats.index_terms = nterms;
    let globals: [(&[u8], Vec<u8>); 3] = [
        (b"nav.html", render_nav(&tpls, &conf, &facts, &published)),
        (b"search.json", search),
        (b"sitemap.xml", render_sitemap(&conf, &facts, &by_url)),
    ];
    // Every output this build manages with its hash.
    let mut managed: Vec<(&[u8], u64)> =
        published.iter().map(|&i| (&facts[i].url[..], facts[i].out_hash.expect("written or known"))).collect();
    for (path, data) in &globals {
        managed.push((path, outputs.put(path, data, &mut stats)?));
    }
    stats.terms_changed = nterms;
    if let Some(c) = &old {
        let mut changes = Changes::new(words.len());
        for f in published.iter().map(|&i| &facts[i]).filter(|f| f.reparsed) {
            let before = c.pages.get(f.rel).map_or(&[][..], |p| &p.terms);
            changes.compare(before, &f.terms);
        }
        for p in c.pages.values().filter(|p| !by_rel.contains_key(p.rel)) {
            changes.compare(&p.terms, &[]);
        }
        stats.terms_changed = changes.total();
    }

    // Phase 6: deletions, then the cache.
    if let Some(c) = &old {
        let current: FnvSet<&[u8]> = managed.iter().map(|&(p, _)| p).collect();
        let mut stale: Vec<&[u8]> = c.outputs.keys().copied().filter(|p| !current.contains(p)).collect();
        stale.sort_unstable();
        for rel in stale {
            if outputs.is_there(rel) {
                let dest = discover::join(&o.out, rel);
                std::fs::remove_file(&dest).map_err(|_| io_err(path_bytes(&dest)))?;
                stats.outputs_deleted += 1;
            }
        }
    }
    let tpl_list: Vec<(&[u8], u64)> = tpls.list.iter().zip(&tpl_hashes).map(|(t, &h)| (&t.name[..], h)).collect();
    let data = cache::encode(out_arg, conf_hash, &tpl_list, &facts, &words, &managed);
    cache::save(&o.cache, &data).map_err(|_| io_err(path_bytes(&o.cache)))?;
    stats.cache_bytes = cache::dir_size(&o.cache);
    Ok(stats)
}
