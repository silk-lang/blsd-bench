//! Build orchestration, in explicit phases (spec/m3.md):
//!
//! 1. inputs check, cache load (incremental mode), `site.conf`, templates
//!    (parsed and checked once);
//! 2. per page, in path order: read and hash; an unchanged page takes its
//!    facts from the cache, every other page is parsed ([`page::parse_page`]);
//! 3. output collisions, then link resolution of every published page from
//!    facts;
//! 4. render the published pages that need it (section 5), with bodies
//!    whose cross-reference labels are filled from current titles;
//! 5. navigation, search index and sitemap from page facts;
//! 6. write changed outputs, delete stale ones, then save the cache (no
//!    file under OUT or CACHE is touched before this phase).

use std::collections::HashSet;
use std::os::unix::ffi::OsStrExt;
use std::path::{Path, PathBuf};

use crate::cache::{self, OldCache};
use crate::config::{self, Config};
use crate::diag::{Category, Result, SiteError};
use crate::discover;
use crate::escape::{json_string_into, xml_escape_into};
use crate::facts::{fill_body, term_map, Facts};
use crate::links::{self, Resolved};
use crate::page;
use crate::stats::Stats;
use crate::template::{self, Scope, TNode, Templates, Val};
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

fn tag_scopes(tags: &[Vec<u8>]) -> Vec<Scope<'_>> {
    tags.iter().map(|t| Scope { fields: vec![(&b"name"[..], Val::Str(t))] }).collect()
}

fn decimal(n: i64) -> Vec<u8> {
    let mut v = Vec::new();
    push_int(&mut v, n);
    v
}

/// Phase 4: one published page through its template; `body` is filled.
fn render_page(tpls: &Templates, conf: &Config, f: &Facts, body: &[u8]) -> Vec<u8> {
    let root = b"../".repeat(f.depth);
    let weight = decimal(f.weight as i64);
    let tags = tag_scopes(&f.tags);
    let scope = Scope {
        fields: vec![
            (b"site_title", Val::Str(&conf.title)),
            (b"base_url", Val::Str(&conf.base_url)),
            (b"root", Val::Str(&root)),
            (b"url", Val::Str(&f.url)),
            (b"title", Val::Str(&f.title)),
            (b"weight", Val::Str(&weight)),
            (b"body", Val::Frag(body)),
            (b"toc", Val::Frag(&f.toc)),
            (b"tags", Val::List(&tags)),
        ],
    };
    let ti = tpls.index(&f.template).expect("page template checked");
    let mut html = Vec::with_capacity(body.len() + 1024);
    tpls.render(ti, &scope, &mut html);
    html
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
                (&b"title"[..], Val::Str(&pages[i].title)),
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
/// published pages sorted by URL. Returns the file and the term count.
fn render_search(pages: &[Facts], by_url: &[usize]) -> (Vec<u8>, u64) {
    let mut postings: FnvMap<&[u8], Vec<(u32, u32)>> = FnvMap::default();
    for (num, &i) in by_url.iter().enumerate() {
        for (term, c) in &pages[i].terms {
            postings.entry(term).or_default().push((num as u32, *c));
        }
    }
    let mut terms: Vec<_> = postings.into_iter().collect();
    terms.sort_unstable_by(|a, b| a.0.cmp(b.0));
    let mut out = Vec::new();
    out.extend_from_slice(b"{\"pages\":[\n");
    for (k, &i) in by_url.iter().enumerate() {
        if k > 0 {
            out.extend_from_slice(b",\n");
        }
        out.extend_from_slice(b"{\"url\":");
        json_string_into(&mut out, &pages[i].url);
        out.extend_from_slice(b",\"title\":");
        json_string_into(&mut out, &pages[i].title);
        out.push(b'}');
    }
    out.extend_from_slice(b"\n],\"terms\":[\n");
    for (k, (term, posts)) in terms.iter().enumerate() {
        if k > 0 {
            out.extend_from_slice(b",\n");
        }
        out.push(b'[');
        json_string_into(&mut out, term);
        out.extend_from_slice(b",[");
        for (j, &(p, c)) in posts.iter().enumerate() {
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

/// `terms_changed` of an incremental build (spec/m3.md section 6): terms
/// whose count changed for some page. `old` holds the cached facts of the
/// pages not reused (reparsed or gone); reused pages have no changes.
fn terms_changed(old: &OldCache, facts: &[Facts], by_rel: &FnvMap<&[u8], usize>) -> u64 {
    let empty: FnvMap<&[u8], u32> = FnvMap::default();
    let mut changed: FnvSet<&[u8]> = FnvSet::default();
    for &i in by_rel.values() {
        let f = &facts[i];
        if !f.reparsed {
            continue;
        }
        let o = match old.pages.get(&f.rel) {
            Some(c) if !c.draft => term_map(&c.terms),
            _ => empty.clone(),
        };
        for (t, c) in &f.terms {
            if o.get(&t[..]) != Some(c) {
                changed.insert(t);
            }
        }
        let n = term_map(&f.terms);
        for t in o.keys() {
            if !n.contains_key(t) {
                changed.insert(t);
            }
        }
    }
    for (rel, c) in &old.pages {
        if c.draft || by_rel.contains_key(&rel[..]) {
            continue;
        }
        for (t, _) in &c.terms {
            changed.insert(t);
        }
    }
    changed.len() as u64
}

pub fn build(o: &Options) -> Result<Stats> {
    let mut stats = Stats::default();
    let src = &o.src;
    let out_arg = path_bytes(&o.out);

    // Phase 1: inputs, cache, settings, templates.
    check_inputs(src)?;
    let mut old = match o.mode {
        Mode::Incremental => cache::load(&o.cache, out_arg),
        Mode::Full => None,
    };
    stats.cache_used = old.is_some() as u64;
    let cdata = read_input(src, config::PATH, &mut stats)?;
    let conf = config::parse(&cdata)?;
    let conf_hash = fnv1a64(&cdata);
    let tpls = load_templates(src, &mut stats)?;
    let tpl_hashes: Vec<u64> = tpls.list.iter().map(|t| fnv1a64(&t.source)).collect();

    // Phase 2: pages, in path order; unchanged pages come from the cache.
    let paths = discover::discover_pages(src).map_err(|_| io_err(b"content"))?;
    let mut facts: Vec<Facts> = Vec::with_capacity(paths.len());
    for rel in paths {
        if !page::valid_page_path(&rel) {
            return Err(SiteError::new(Category::BadPath, &rel, 0));
        }
        let data = read_input(src, &rel, &mut stats)?;
        let h = fnv1a64(&data);
        let cached = match &mut old {
            Some(c) if c.pages.get(&rel).is_some_and(|f| f.hash == h) => c.pages.remove(&rel),
            _ => None,
        };
        let f = match cached {
            Some(f) => {
                if let Some(off) = f.template_off {
                    if !tpls.is_page_template(&f.template) {
                        return Err(SiteError::new(Category::BadValue, &rel, off));
                    }
                }
                f
            }
            None => {
                let p = page::parse_page(rel, data, &tpls)?;
                stats.pages_parsed += 1;
                let name = tpls.list[p.template].name.clone();
                Facts::from_page(p, h, &name)
            }
        };
        facts.push(f);
    }

    // Phase 3: collisions and links, published pages in path order.
    let published: Vec<usize> = (0..facts.len()).filter(|&i| !facts[i].draft).collect();
    for &i in &published {
        if RESERVED.contains(&&facts[i].url[..]) {
            return Err(SiteError::new(Category::OutputCollision, &facts[i].rel, 0));
        }
    }
    let mut resolved: Vec<Option<Vec<Resolved>>> = (0..facts.len()).map(|_| None).collect();
    {
        let by_rel: FnvMap<&[u8], usize> = published.iter().map(|&i| (&facts[i].rel[..], i)).collect();
        for &i in &published {
            let (r, n) = links::resolve(&facts, i, &by_rel)?;
            stats.links_resolved += n;
            if facts[i].reparsed {
                resolved[i] = Some(r);
            }
        }
    }

    // Phase 4: what must be rendered (spec/m3.md section 5), then render.
    let changed_tpl: Vec<bool> = match &old {
        Some(c) => tpls.list.iter().zip(&tpl_hashes).map(|(t, h)| c.templates.get(&t.name) != Some(h)).collect(),
        None => vec![true; tpls.list.len()],
    };
    let conf_changed = old.as_ref().is_none_or(|c| c.conf_hash != conf_hash);
    let title_changed: Vec<bool> = facts
        .iter()
        .map(|f| match old.as_ref().and_then(|c| c.pages.get(&f.rel)) {
            Some(c) => !f.draft && !c.draft && c.title != f.title,
            None => false,
        })
        .collect();
    for &i in &published {
        if let Some(r) = resolved[i].take() {
            let rels: Vec<Vec<u8>> =
                r.iter().map(|x| x.target.map_or_else(Vec::new, |t| facts[t].rel.clone())).collect();
            facts[i].render_body(&r, &rels);
        }
    }
    let by_rel: FnvMap<&[u8], usize> = published.iter().map(|&i| (&facts[i].rel[..], i)).collect();
    let mut closure_memo: Vec<Option<bool>> = vec![None; tpls.list.len()];
    let old_outputs = old.as_ref().map(|c| &c.outputs);
    let differs = |path: &[u8], h: u64| old_outputs.is_none_or(|m| m.get(path) != Some(&h));
    // Every output this build manages with its hash; the bytes to write.
    let mut outputs: Vec<(Vec<u8>, u64)> = Vec::with_capacity(published.len() + 3);
    let mut writes: Vec<(Vec<u8>, Vec<u8>)> = Vec::new();
    let mut new_out_hash: Vec<(usize, u64)> = Vec::new();
    for &i in &published {
        let f = &facts[i];
        let body = f.body.as_ref().expect("published page has a body");
        let ti = tpls.index(&f.template).expect("page template checked");
        let dest = discover::join(&o.out, &f.url);
        let mut dest_file: Option<bool> = None;
        let mut is_file = || *dest_file.get_or_insert_with(|| discover::is_file_nofollow(&dest));
        let need = old.is_none()
            || f.reparsed
            || conf_changed
            || *closure_memo[ti].get_or_insert_with(|| closure_changed(&tpls, ti, &changed_tpl))
            || body.slots.iter().any(|s| by_rel.get(&s.target[..]).is_some_and(|&t| title_changed[t]))
            || f.out_hash.is_none()
            || !is_file();
        if !need {
            outputs.push((f.url.clone(), f.out_hash.expect("checked")));
            continue;
        }
        let filled = fill_body(body, &facts, &by_rel);
        let html = render_page(&tpls, &conf, f, &filled);
        stats.pages_rendered += 1;
        let h = fnv1a64(&html);
        if differs(&f.url, h) || !is_file() {
            writes.push((f.url.clone(), html));
        }
        new_out_hash.push((i, h));
        outputs.push((f.url.clone(), h));
    }

    // Phase 5: global outputs, always recomputed from facts.
    let mut by_url = published.clone();
    by_url.sort_by(|&a, &b| facts[a].url.cmp(&facts[b].url));
    let (search, nterms) = render_search(&facts, &by_url);
    stats.index_terms = nterms;
    let globals: [(&[u8], Vec<u8>); 3] = [
        (b"nav.html", render_nav(&tpls, &conf, &facts, &published)),
        (b"search.json", search),
        (b"sitemap.xml", render_sitemap(&conf, &facts, &by_url)),
    ];
    for (path, data) in globals {
        let h = fnv1a64(&data);
        if differs(path, h) || !discover::is_file_nofollow(&discover::join(&o.out, path)) {
            writes.push((path.to_vec(), data));
        }
        outputs.push((path.to_vec(), h));
    }
    stats.terms_changed = match &old {
        Some(c) => terms_changed(c, &facts, &by_rel),
        None => nterms,
    };
    let mut stale: Vec<&[u8]> = Vec::new();
    if let Some(c) = &old {
        let current: FnvSet<&[u8]> = outputs.iter().map(|(p, _)| &p[..]).collect();
        stale = c.outputs.keys().map(|p| &p[..]).filter(|p| !current.contains(p)).collect();
        stale.sort_unstable();
    }

    // Phase 6: writes, then deletions, then the cache.
    discover::ensure_dir(&o.out).map_err(|_| io_err(out_arg))?;
    let mut made: HashSet<PathBuf> = HashSet::new();
    for (rel, data) in &writes {
        let dest = discover::join(&o.out, rel);
        if let Some(parent) = dest.parent() {
            if !made.contains(parent) {
                discover::ensure_dir(parent).map_err(|_| io_err(path_bytes(&dest)))?;
                made.insert(parent.to_path_buf());
            }
        }
        std::fs::write(&dest, data).map_err(|_| io_err(path_bytes(&dest)))?;
        stats.outputs_written += 1;
    }
    for rel in &stale {
        let dest = discover::join(&o.out, rel);
        if discover::is_file_nofollow(&dest) {
            std::fs::remove_file(&dest).map_err(|_| io_err(path_bytes(&dest)))?;
            stats.outputs_deleted += 1;
        }
    }
    drop(stale);
    drop(writes);
    let tpl_list: Vec<(&[u8], u64)> = tpls.list.iter().zip(&tpl_hashes).map(|(t, &h)| (&t.name[..], h)).collect();
    for (i, h) in new_out_hash {
        facts[i].out_hash = Some(h);
    }
    let data = cache::encode(out_arg, conf_hash, &tpl_list, &facts, &outputs);
    cache::save(&o.cache, &data).map_err(|_| io_err(path_bytes(&o.cache)))?;
    stats.cache_bytes = cache::dir_size(&o.cache);
    Ok(stats)
}
