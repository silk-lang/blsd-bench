//! Link resolution across pages (spec/m2.md section 6), from page facts
//! only: a page's link list and the published pages' URLs and anchors.

use std::borrow::Cow;

use crate::diag::{Category, Result, SiteError};
use crate::facts::Facts;
use crate::text::FnvMap;

/// Resolution result of one link fact.
#[derive(Clone, Debug, Default)]
pub struct Resolved<'a> {
    pub href: Cow<'a, [u8]>,
    /// Target page path (links to pages only).
    pub target: &'a [u8],
}

/// Relative URL from a page at `from` to `to` (both site-relative URLs).
pub fn relative_url(out: &mut Vec<u8>, from: &[u8], to: &[u8]) {
    // What both have up to their last common slash.
    let common = from.iter().zip(to).take_while(|(a, b)| a == b).map(|(&a, _)| a);
    let shared = common.enumerate().filter(|&(_, b)| b == b'/').last().map_or(0, |(i, _)| i + 1);
    for _ in from[shared..].iter().filter(|&&b| b == b'/') {
        out.extend_from_slice(b"../");
    }
    out.extend_from_slice(&to[shared..]);
}

fn is_external(dest: &[u8]) -> bool {
    dest.windows(3).any(|w| w == b"://") || dest.starts_with(b"mailto:")
}

/// Resolve every link of `pages[pi]` (its links are in offset order) from
/// facts only. `published` maps a page path (`content/....md`) to its
/// index. Returns the count of resolved internal links. The resolutions go to
/// `out`, indexed like the page's links; a page from the cache is only
/// checked, as its body has them already.
pub fn resolve<'a>(
    pages: &[Facts<'a>],
    pi: usize,
    published: &FnvMap<&[u8], usize>,
    out: &mut Vec<Resolved<'a>>,
) -> Result<u64> {
    let page = &pages[pi];
    out.clear();
    let mut count = 0;
    let mut key = Vec::new();
    let mut segs: Vec<&[u8]> = Vec::new();
    for l in &page.links {
        let err = |c| Err(SiteError::new(c, page.rel, l.offset));
        let dest = l.dest;
        if !l.xref {
            if is_external(dest) {
                out.push(Resolved { href: Cow::Borrowed(dest), target: b"" });
                continue;
            }
            if let Some(a) = dest.strip_prefix(b"#") {
                if !page.anchors.contains(a) {
                    return err(Category::BrokenAnchor);
                }
                out.push(Resolved { href: Cow::Borrowed(dest), target: b"" });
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
            out.push(Resolved { href: Cow::Borrowed(dest), target: b"" });
            continue;
        }
        segs.clear();
        let mut path = p;
        if let Some(rest) = p.strip_prefix(b"/") {
            path = rest;
        } else {
            // The directories of the page below content/.
            segs.extend(page.rel[b"content/".len()..].split(|&b| b == b'/'));
            segs.pop();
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
        count += 1;
        if page.page.is_none() {
            continue;
        }
        let mut href = Vec::with_capacity(tp.url.len() + 16);
        relative_url(&mut href, &page.url, &tp.url);
        if let Some(f) = frag {
            href.push(b'#');
            href.extend_from_slice(f);
        }
        out.push(Resolved { href: Cow::Owned(href), target: tp.rel });
    }
    Ok(count)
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
        assert_eq!(rel(b"x/y/a.html", b"x/yz/a.html"), b"../yz/a.html");
    }
}
