//! The incremental build cache (spec/m3.md section 2): one binary file
//! `CACHE/siteb-cache.bin`, see "Cache format" in README.md.
//!
//! Layout: `PAYLOAD | LEN | SUM`, where `LEN` is the payload length and
//! `SUM` the FNV-1a 64 of `PAYLOAD | LEN`, both u64 little endian. The
//! payload is a sequence of unsigned LEB128 integers and byte strings
//! (LEB128 length, then the bytes).

use std::borrow::Cow;
use std::fs;
use std::io;
use std::path::Path;

use crate::facts::{url_of, Body, Facts, Slot};
use crate::inline::LinkFact;
use crate::terms::{TermCount, Vocabulary};
use crate::text::{fnv1a64, FnvMap, FnvSet};

pub const FILE: &str = "siteb-cache.bin";
pub const TMP_FILE: &str = "siteb-cache.bin.tmp";
pub const SCHEMA: &[u8] = b"siteb-rust-cache-m3.1";

/// What a usable cache gives a build. It borrows from the bytes of the file.
#[derive(Debug, Default)]
pub struct OldCache<'a> {
    pub conf_hash: u64,
    /// Template name -> hash of its file.
    pub templates: FnvMap<&'a [u8], u64>,
    /// Page path -> facts (not yet reused).
    pub pages: FnvMap<&'a [u8], Facts<'a>>,
    /// Managed output path -> hash of its bytes.
    pub outputs: FnvMap<&'a [u8], u64>,
}

// ---------------------------------------------------------------- writing

struct Writer {
    buf: Vec<u8>,
}

impl Writer {
    fn uint(&mut self, mut v: u64) {
        loop {
            let b = (v & 0x7f) as u8;
            v >>= 7;
            if v == 0 {
                self.buf.push(b);
                return;
            }
            self.buf.push(b | 0x80);
        }
    }
    fn bytes(&mut self, b: &[u8]) {
        self.uint(b.len() as u64);
        self.buf.extend_from_slice(b);
    }
    fn u64(&mut self, v: u64) {
        self.buf.extend_from_slice(&v.to_le_bytes());
    }
    /// `None` as 0, `Some(v)` as `v + 1`.
    fn opt(&mut self, v: Option<usize>) {
        self.uint(v.map_or(0, |v| v as u64 + 1));
    }
}

fn encode_page(w: &mut Writer, f: &Facts, words: &[&[u8]]) {
    w.bytes(f.rel);
    w.u64(f.hash);
    w.uint(f.draft as u64);
    w.bytes(f.title);
    // Weights are within +-1000000; zigzag keeps them small.
    w.uint(((f.weight << 1) ^ (f.weight >> 31)) as u32 as u64);
    w.uint(f.tags.len() as u64);
    for t in &f.tags {
        w.bytes(t);
    }
    w.bytes(f.template);
    w.opt(f.template_off);
    w.uint(f.anchors.len() as u64);
    for a in &f.anchors {
        w.bytes(a);
    }
    w.bytes(&f.toc);
    w.uint(f.links.len() as u64);
    for l in &f.links {
        w.uint(l.offset as u64);
        w.uint(l.xref as u64);
        w.bytes(l.dest);
    }
    w.uint(f.terms.len() as u64);
    for t in &f.terms {
        w.bytes(words[t.word as usize]);
        w.uint(t.count as u64);
    }
    match &f.body {
        None => w.uint(0),
        Some(b) => {
            w.uint(1);
            w.bytes(&b.html);
            w.uint(b.slots.len() as u64);
            for s in &b.slots {
                w.uint(s.pos as u64);
                w.bytes(s.target);
            }
        }
    }
    match f.out_hash {
        None => w.uint(0),
        Some(h) => {
            w.uint(1);
            w.u64(h);
        }
    }
}

/// Serialize a whole cache (with length and checksum trailer). `words` are
/// those that the facts count, by number.
pub fn encode(
    out_arg: &[u8],
    conf_hash: u64,
    templates: &[(&[u8], u64)],
    facts: &[Facts],
    words: &[&[u8]],
    outputs: &[(&[u8], u64)],
) -> Vec<u8> {
    let mut w = Writer { buf: Vec::with_capacity(1 << 16) };
    w.bytes(SCHEMA);
    w.bytes(out_arg);
    w.u64(conf_hash);
    w.uint(templates.len() as u64);
    for (name, h) in templates {
        w.bytes(name);
        w.u64(*h);
    }
    w.uint(facts.len() as u64);
    for f in facts {
        encode_page(&mut w, f, words);
    }
    w.uint(outputs.len() as u64);
    for (path, h) in outputs {
        w.bytes(path);
        w.u64(*h);
    }
    let mut buf = w.buf;
    let len = (buf.len() as u64).to_le_bytes();
    buf.extend_from_slice(&len);
    let sum = fnv1a64(&buf);
    buf.extend_from_slice(&sum.to_le_bytes());
    buf
}

/// Write the cache atomically: a temporary file in `dir`, then a rename.
pub fn save(dir: &Path, data: &[u8]) -> io::Result<()> {
    fs::create_dir_all(dir)?;
    let tmp = dir.join(TMP_FILE);
    fs::write(&tmp, data)?;
    fs::rename(&tmp, dir.join(FILE))
}

// ---------------------------------------------------------------- reading

struct Reader<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> Reader<'a> {
    fn uint(&mut self) -> Option<u64> {
        let mut v: u64 = 0;
        let mut shift = 0;
        loop {
            let b = *self.data.get(self.pos)?;
            self.pos += 1;
            if shift >= 64 || (shift == 63 && b > 1) {
                return None;
            }
            v |= ((b & 0x7f) as u64) << shift;
            if b & 0x80 == 0 {
                return Some(v);
            }
            shift += 7;
        }
    }
    fn usize(&mut self) -> Option<usize> {
        usize::try_from(self.uint()?).ok()
    }
    /// A count of items each at least one byte long.
    fn count(&mut self) -> Option<usize> {
        let n = self.usize()?;
        (n <= self.data.len() - self.pos).then_some(n)
    }
    fn bytes(&mut self) -> Option<&'a [u8]> {
        let n = self.usize()?;
        let end = self.pos.checked_add(n)?;
        let b = self.data.get(self.pos..end)?;
        self.pos = end;
        Some(b)
    }
    fn u64(&mut self) -> Option<u64> {
        let b = self.data.get(self.pos..self.pos + 8)?;
        self.pos += 8;
        Some(u64::from_le_bytes(b.try_into().ok()?))
    }
    fn flag(&mut self) -> Option<bool> {
        match self.uint()? {
            0 => Some(false),
            1 => Some(true),
            _ => None,
        }
    }
    fn opt(&mut self) -> Option<Option<usize>> {
        Some(self.usize()?.checked_sub(1))
    }
}

fn decode_page<'a>(r: &mut Reader<'a>, vocabulary: &mut Vocabulary<'a>) -> Option<Facts<'a>> {
    let rel = r.bytes()?;
    if !rel.starts_with(b"content/") || !rel.ends_with(b".md") || rel.len() < b"content/.md".len() {
        return None;
    }
    let hash = r.u64()?;
    let draft = r.flag()?;
    let title = r.bytes()?;
    let z = u32::try_from(r.uint()?).ok()?;
    let weight = ((z >> 1) as i32) ^ -((z & 1) as i32);
    let n = r.count()?;
    let mut tags = Vec::with_capacity(n);
    for _ in 0..n {
        tags.push(r.bytes()?);
    }
    let template = r.bytes()?;
    let template_off = r.opt()?;
    let n = r.count()?;
    let mut anchors = FnvSet::default();
    anchors.reserve(n);
    for _ in 0..n {
        anchors.insert(Cow::Borrowed(r.bytes()?));
    }
    let toc = Cow::Borrowed(r.bytes()?);
    let n = r.count()?;
    let mut links = Vec::with_capacity(n);
    for _ in 0..n {
        let offset = r.usize()?;
        let xref = r.flag()?;
        links.push(LinkFact { xref, dest: r.bytes()?, offset });
    }
    let n = r.count()?;
    let mut terms = Vec::with_capacity(n);
    for _ in 0..n {
        let word = vocabulary.number(r.bytes()?);
        terms.push(TermCount { word, count: u32::try_from(r.uint()?).ok()? });
    }
    let body = if r.flag()? {
        let html = r.bytes()?;
        let n = r.count()?;
        let mut slots = Vec::with_capacity(n);
        let mut prev = 0;
        for _ in 0..n {
            let pos = r.usize()?;
            if pos < prev || pos > html.len() {
                return None;
            }
            prev = pos;
            slots.push(Slot { pos, target: r.bytes()? });
        }
        Some(Body { html: Cow::Borrowed(html), slots })
    } else {
        None
    };
    let out_hash = if r.flag()? { Some(r.u64()?) } else { None };
    let (url, depth) = url_of(rel);
    Some(Facts {
        rel,
        hash,
        draft,
        title,
        weight,
        tags,
        template,
        template_off,
        url,
        depth,
        anchors,
        toc,
        links,
        terms,
        body,
        out_hash,
        reparsed: false,
        page: None,
    })
}

/// Check the trailer and decode. `None` when damaged, of another schema or
/// written for another `OUT` argument.
pub fn decode<'a>(data: &'a [u8], out_arg: &[u8], vocabulary: &mut Vocabulary<'a>) -> Option<OldCache<'a>> {
    if data.len() < 16 {
        return None;
    }
    let plen = data.len() - 16;
    let len = u64::from_le_bytes(data[plen..plen + 8].try_into().ok()?);
    let sum = u64::from_le_bytes(data[plen + 8..].try_into().ok()?);
    if len != plen as u64 || sum != fnv1a64(&data[..plen + 8]) {
        return None;
    }
    let mut r = Reader { data: &data[..plen], pos: 0 };
    if r.bytes()? != SCHEMA || r.bytes()? != out_arg {
        return None;
    }
    let mut c = OldCache { conf_hash: r.u64()?, ..OldCache::default() };
    let n = r.count()?;
    for _ in 0..n {
        let name = r.bytes()?;
        c.templates.insert(name, r.u64()?);
    }
    let n = r.count()?;
    c.pages.reserve(n);
    for _ in 0..n {
        let f = decode_page(&mut r, vocabulary)?;
        c.pages.insert(f.rel, f);
    }
    let n = r.count()?;
    for _ in 0..n {
        let path = r.bytes()?;
        c.outputs.insert(path, r.u64()?);
    }
    (r.pos == plen).then_some(c)
}

/// The bytes of the cache in `dir`; `None` when missing or unreadable.
pub fn read(dir: &Path) -> Option<Vec<u8>> {
    fs::read(dir.join(FILE)).ok()
}

/// Total size of the files under `dir` (symlinks counted, not followed).
pub fn dir_size(dir: &Path) -> u64 {
    let mut total = 0;
    let Ok(rd) = fs::read_dir(dir) else { return 0 };
    for ent in rd.flatten() {
        let Ok(ft) = ent.file_type() else { continue };
        if ft.is_dir() {
            total += dir_size(&ent.path());
        } else if let Ok(m) = fs::symlink_metadata(ent.path()) {
            total += m.len();
        }
    }
    total
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn roundtrip_and_damage() {
        let page = Facts {
            rel: b"content/a/b.md",
            hash: 7,
            draft: false,
            title: b"T",
            weight: -1000000,
            tags: vec![b"x"],
            template: b"page",
            template_off: Some(12),
            url: b"a/b.html".to_vec(),
            depth: 1,
            anchors: [Cow::Borrowed(&b"h"[..])].into_iter().collect(),
            toc: Cow::Borrowed(b"<ul>"),
            links: vec![LinkFact { xref: true, dest: b"c", offset: 40 }],
            terms: vec![TermCount { word: 0, count: 3 }],
            body: Some(Body { html: Cow::Borrowed(b"<p></p>"), slots: vec![Slot { pos: 3, target: b"content/c.md" }] }),
            out_hash: Some(u64::MAX),
            reparsed: true,
            page: None,
            };
        let data = encode(b"out", 5, &[(b"page", 9)], &[page], &[b"ab"], &[(b"a/b.html", 1)]);
        let mut vocabulary = Vocabulary::default();
        let c = decode(&data, b"out", &mut vocabulary).expect("usable");
        assert_eq!(vocabulary.words(), [b"ab"]);
        let f = &c.pages[&b"content/a/b.md"[..]];
        assert_eq!((f.weight, f.template_off, f.depth, f.out_hash), (-1000000, Some(12), 1, Some(u64::MAX)));
        assert_eq!(f.body.as_ref().unwrap().slots[0].pos, 3);
        assert_eq!(c.templates[&b"page"[..]], 9);
        assert!(decode(&data, b"out/", &mut Vocabulary::default()).is_none());
        assert!(decode(&data[..data.len() - 1], b"out", &mut Vocabulary::default()).is_none());
        let mut longer = data.clone();
        longer.push(0);
        assert!(decode(&longer, b"out", &mut Vocabulary::default()).is_none());
        for i in 0..data.len() {
            let mut d = data.clone();
            d[i] ^= 0x20;
            assert!(decode(&d, b"out", &mut Vocabulary::default()).is_none());
        }
    }
}
