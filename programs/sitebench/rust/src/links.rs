//! Link resolution across pages (spec/m2.md section 6), from page facts
//! only: a page's link list and the published pages' URLs and anchors.

use crate::diag::{Category, Result, SiteError};
use crate::facts::Facts;
use crate::text::FnvMap;

/// Resolution result of one link fact.
#[derive(Clone, Debug, Default)]
pub struct Resolved {
    pub href: Vec<u8>,
    /// Target page index (cross-references only).
    pub target: Option<usize>,
}

/// Relative URL from a page at `from` to `to` (both site-relative URLs).
pub fn relative_url(out: &mut Vec<u8>, from: &[u8], to: &[u8]) {
    let fdirs: Vec<&[u8]> = from.split(|&b| b == b'/').collect();
    let fdirs = &fdirs[..fdirs.len() - 1];
    let tparts: Vec<&[u8]> = to.split(|&b| b == b'/').collect();
    let tdirs = &tparts[..tparts.len() - 1];
    let mut k = 0;
    while k < fdirs.len() && k < tdirs.len() && fdirs[k] == tdirs[k] {
        k += 1;
    }
    for _ in k..fdirs.len() {
        out.extend_from_slice(b"../");
    }
    for (i, p) in tparts[k..].iter().enumerate() {
        if i > 0 {
            out.push(b'/');
        }
        out.extend_from_slice(p);
    }
}

fn is_external(dest: &[u8]) -> bool {
    dest.windows(3).any(|w| w == b"://") || dest.starts_with(b"mailto:")
}

/// Resolve every link of `pages[pi]` (its links are in offset order) from
/// facts only. `published` maps a page path (`content/....md`) to its
/// index. Returns the resolutions (indexed like the page's links) and the
/// count of resolved internal links.
pub fn resolve(pages: &[Facts], pi: usize, published: &FnvMap<&[u8], usize>) -> Result<(Vec<Resolved>, u64)> {
    let page = &pages[pi];
    let mut out = vec![Resolved::default(); page.links.len()];
    // Directories of the page path below content/.
    let rel_dirs: Vec<&[u8]> = {
        let mut v: Vec<&[u8]> = page.rel.split(|&b| b == b'/').collect();
        v.pop();
        v.remove(0);
        v
    };
    let mut count = 0;
    let mut key = Vec::new();
    let mut segs: Vec<&[u8]> = Vec::new();
    for (id, l) in page.links.iter().enumerate() {
        let err = |c| Err(SiteError::new(c, &page.rel, l.offset));
        let dest = &l.dest[..];
        if !l.xref {
            if is_external(dest) {
                out[id].href = dest.to_vec();
                continue;
            }
            if let Some(a) = dest.strip_prefix(b"#") {
                if !page.anchors.contains(a) {
                    return err(Category::BrokenAnchor);
                }
                out[id].href = dest.to_vec();
                count += 1;
                continue;
            }
        }
        let (p, frag) = match dest.iter().position(|&b| b == b'#') {
            Some(h) => (&dest[..h], Some(&dest[h + 1..])),
            None => (dest, None),
        };
        if !p.ends_with(b".md") {
            if l.xref {
                return err(Category::BrokenLink);
            }
            out[id].href = dest.to_vec();
            continue;
        }
        segs.clear();
        let mut path = p;
        if let Some(rest) = p.strip_prefix(b"/") {
            path = rest;
        } else {
            segs.extend_from_slice(&rel_dirs);
        }
        // `lstrip(b"/")`: all leading slashes go.
        while let Some(rest) = path.strip_prefix(b"/") {
            path = rest;
        }
        let mut bad = false;
        for s in path.split(|&b| b == b'/') {
            match s {
                b"" | b"." => {}
                b".." => {
                    if segs.pop().is_none() {
                        bad = true;
                        break;
                    }
                }
                _ => segs.push(s),
            }
        }
        let target = if bad || segs.is_empty() {
            None
        } else {
            key.clear();
            key.extend_from_slice(b"content");
            for s in &segs {
                key.push(b'/');
                key.extend_from_slice(s);
            }
            published.get(&key[..]).copied()
        };
        let Some(t) = target else {
            return err(Category::BrokenLink);
        };
        let tp = &pages[t];
        if let Some(f) = frag {
            if !tp.anchors.contains(f) {
                return err(Category::BrokenAnchor);
            }
        }
        let mut href = Vec::new();
        relative_url(&mut href, &page.url, &tp.url);
        if let Some(f) = frag {
            href.push(b'#');
            href.extend_from_slice(f);
        }
        out[id] = Resolved { href, target: l.xref.then_some(t) };
        count += 1;
    }
    Ok((out, count))
}

#[cfg(test)]
mod tests {
    use super::relative_url;

    fn rel(a: &[u8], b: &[u8]) -> Vec<u8> {
        let mut out = Vec::new();
        relative_url(&mut out, a, b);
        out
    }

    #[test]
    fn relative_urls() {
        assert_eq!(rel(b"a.html", b"b.html"), b"b.html");
        assert_eq!(rel(b"x/y/a.html", b"x/z/b.html"), b"../z/b.html");
        assert_eq!(rel(b"a.html", b"x/b.html"), b"x/b.html");
        assert_eq!(rel(b"x/a.html", b"b.html"), b"../b.html");
    }
}
