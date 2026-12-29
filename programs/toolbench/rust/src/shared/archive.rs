//! Archive formats of spec/full.md 8, implemented here: ustar headers,
//! the common `ar` format, SVR4 `newc` cpio entries, unsafe member names
//! and member extraction.

use std::ffi::OsStr;
use std::io::{self, ErrorKind, Write};
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::PermissionsExt;
use std::path::Path;

use crate::shared::fsx;

/// Malformed archive data.
#[derive(Debug)]
pub struct Invalid;

fn path(p: &[u8]) -> &Path {
    Path::new(OsStr::from_bytes(p))
}

/// Absolute, or with a `..` component (spec/full.md 1).
pub fn unsafe_name(name: &[u8]) -> bool {
    name.starts_with(b"/") || name.split(|&b| b == b'/').any(|c| c == b"..")
}

/// v in base 8 or 16, zero-padded to `width` (a leading `-` for negative
/// values counts toward the width).
fn padded(v: i64, width: usize, hex: bool) -> Vec<u8> {
    let digits = if hex { format!("{:X}", v.unsigned_abs()) } else { format!("{:o}", v.unsigned_abs()) };
    let sign = if v < 0 { "-" } else { "" };
    let fill = width.saturating_sub(sign.len() + digits.len());
    format!("{sign}{}{digits}", "0".repeat(fill)).into_bytes()
}

// ---------------------------------------------------------------- tar

/// Typeflags of the members tar creates and extracts.
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    File,
    Dir,
    Link,
}

/// (prefix, name) fitting the ustar fields, or None.
fn tar_split_name(name: &[u8]) -> Option<(&[u8], &[u8])> {
    if name.len() <= 100 {
        return Some((b"", name));
    }
    let i = (0..name.len()).find(|&i| name[i] == b'/' && name.len() - i - 1 <= 100)?;
    (name.len() - i > 1 && i <= 155).then(|| (&name[..i], &name[i + 1..]))
}

/// A ustar header block, or None when the name or link does not fit.
pub fn tar_header(name: &[u8], mode: u32, size: u64, mtime: i64, kind: Kind, link: &[u8]) -> Option<[u8; 512]> {
    let (prefix, short) = tar_split_name(name)?;
    if link.len() > 100 {
        return None;
    }
    let mut h = [0u8; 512];
    let mut put = |off: usize, b: &[u8]| {
        let end = (off + b.len()).min(512);
        h[off..end].copy_from_slice(&b[..end - off]);
    };
    let field = |v: i64, w: usize| [padded(v, w, false), vec![0]].concat();
    put(0, short);
    put(100, &field(i64::from(mode), 7));
    put(108, &field(0, 7));
    put(116, &field(0, 7));
    put(124, &field(size as i64, 11));
    put(136, &field(mtime, 11));
    put(148, b"        ");
    put(
        156,
        match kind {
            Kind::File => b"0",
            Kind::Dir => b"5",
            Kind::Link => b"2",
        },
    );
    put(157, link);
    put(257, b"ustar\0");
    put(263, b"00");
    put(329, &field(0, 7));
    put(337, &field(0, 7));
    put(345, prefix);
    let sum: u64 = h.iter().map(|&b| u64::from(b)).sum();
    let mut ck = padded(sum as i64, 6, false);
    ck.extend_from_slice(b"\0 ");
    let end = (148 + ck.len()).min(512);
    h[148..end].copy_from_slice(&ck[..end - 148]);
    Some(h)
}

/// A numeric header field: octal digits after optional spaces, ending at
/// a NUL, a space or the field end.
fn parse_octal(field: &[u8]) -> Option<u64> {
    let mut i = field.iter().take_while(|&&b| b == b' ').count();
    let mut v: u64 = 0;
    while i < field.len() && field[i] != 0 && field[i] != b' ' {
        let c = field[i];
        if !(b'0'..=b'7').contains(&c) {
            return None;
        }
        v = v.wrapping_mul(8).wrapping_add(u64::from(c - b'0'));
        i += 1;
    }
    Some(v)
}

fn cstr(field: &[u8]) -> &[u8] {
    field.iter().position(|&b| b == 0).map_or(field, |k| &field[..k])
}

/// One tar member as read.
pub struct TarMember<'a> {
    pub name: Vec<u8>,
    pub typeflag: u8,
    pub mode: u64,
    pub size: u64,
    pub mtime: u64,
    pub link: &'a [u8],
    pub body: &'a [u8],
}

/// Reads tar members one at a time.
pub struct TarReader<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> TarReader<'a> {
    pub fn new(data: &'a [u8]) -> Self {
        TarReader { data, pos: 0 }
    }

    /// The next member, None at the end of the archive.
    #[allow(clippy::should_implement_trait)]
    pub fn next(&mut self) -> Result<Option<TarMember<'a>>, Invalid> {
        let data = self.data;
        let n = data.len();
        if self.pos == n {
            return Ok(None);
        }
        let hdr = data.get(self.pos..self.pos + 512).ok_or(Invalid)?;
        if hdr.iter().all(|&b| b == 0) {
            return Ok(None);
        }
        let sum: u64 = hdr[..148].iter().chain(&hdr[156..]).map(|&b| u64::from(b)).sum::<u64>() + 256;
        if parse_octal(&hdr[148..156]) != Some(sum) {
            return Err(Invalid);
        }
        let mode = parse_octal(&hdr[100..108]).ok_or(Invalid)?;
        let size = parse_octal(&hdr[124..136]).ok_or(Invalid)?;
        let mtime = parse_octal(&hdr[136..148]).ok_or(Invalid)?;
        let mut name = cstr(&hdr[..100]).to_vec();
        if &hdr[257..263] == b"ustar\0" {
            let prefix = cstr(&hdr[345..500]);
            if !prefix.is_empty() {
                name = [prefix, b"/", &name].concat();
            }
        }
        let link = cstr(&hdr[157..257]);
        let start = self.pos + 512;
        let size_us = usize::try_from(size).map_err(|_| Invalid)?;
        let end = size_us.checked_next_multiple_of(512).and_then(|s| s.checked_add(start)).ok_or(Invalid)?;
        if end > n {
            return Err(Invalid);
        }
        self.pos = end;
        Ok(Some(TarMember { name, typeflag: hdr[156], mode, size, mtime, link, body: &data[start..start + size_us] }))
    }
}

// ---------------------------------------------------------------- ar

pub const AR_MAGIC: &[u8] = b"!<arch>\n";

/// The members (name, data) of an ar archive.
/// Archive members as (name, data).
pub type Members = Vec<(Vec<u8>, Vec<u8>)>;

pub fn ar_parse(data: &[u8]) -> Result<Members, Invalid> {
    if !data.starts_with(AR_MAGIC) {
        return Err(Invalid);
    }
    let mut members = Vec::new();
    let (mut pos, n) = (8, data.len());
    while pos < n {
        let hdr = data.get(pos..pos + 60).ok_or(Invalid)?;
        if &hdr[58..60] != b"`\n" {
            return Err(Invalid);
        }
        let trim = |f: &[u8]| f.len() - f.iter().rev().take_while(|&&b| b == b' ').count();
        let mut name = &hdr[..trim(&hdr[..16])];
        if let Some(stripped) = name.strip_suffix(b"/") {
            name = stripped;
        }
        let size_f = &hdr[48..48 + trim(&hdr[48..58])];
        if size_f.is_empty() || !size_f.iter().all(u8::is_ascii_digit) {
            return Err(Invalid);
        }
        let size = size_f.iter().try_fold(0usize, |v, &d| v.checked_mul(10)?.checked_add(usize::from(d - b'0')));
        pos += 60;
        let end = size.and_then(|s| pos.checked_add(s)).filter(|&e| e <= n).ok_or(Invalid)?;
        members.push((name.to_vec(), data[pos..end].to_vec()));
        pos = end + (end - pos) % 2;
    }
    Ok(members)
}

fn ljust(b: &[u8], w: usize) -> Vec<u8> {
    let mut v = b.to_vec();
    if v.len() < w {
        v.resize(w, b' ');
    }
    v
}

/// The whole archive in the common format.
pub fn ar_serialize(members: &[(Vec<u8>, Vec<u8>)]) -> Vec<u8> {
    let mut out = AR_MAGIC.to_vec();
    for (name, body) in members {
        out.extend(ljust(&[name, &b"/"[..]].concat(), 16));
        out.extend(ljust(b"0", 12));
        out.extend(ljust(b"0", 6));
        out.extend(ljust(b"0", 6));
        out.extend(ljust(b"644", 8));
        out.extend(ljust(body.len().to_string().as_bytes(), 10));
        out.extend_from_slice(b"`\n");
        out.extend_from_slice(body);
        if body.len() % 2 == 1 {
            out.push(b'\n');
        }
    }
    out
}

// ---------------------------------------------------------------- cpio

/// A newc entry: the first eleven header fields (ino, mode, uid, gid,
/// nlink, mtime, filesize, devmajor, devminor, rdevmajor, rdevminor),
/// then the name and the data. Padding counts from the entry start.
pub fn cpio_entry(fields: [i64; 11], name: &[u8], body: &[u8]) -> Vec<u8> {
    let mut out = b"070701".to_vec();
    for v in fields {
        out.extend(padded(v, 8, true));
    }
    out.extend(padded(name.len() as i64 + 1, 8, true));
    out.extend(padded(0, 8, true));
    let head = out.len();
    out.extend_from_slice(name);
    out.push(0);
    // The header is 110 bytes when every field fits in 8 digits.
    let mut padded_len = out.len() - head + 110;
    while !padded_len.is_multiple_of(4) {
        out.push(0);
        padded_len += 1;
    }
    let data_start = out.len();
    out.extend_from_slice(body);
    while !(out.len() - data_start).is_multiple_of(4) {
        out.push(0);
    }
    out
}

/// Pads an archive with zero bytes to a multiple of `unit`.
pub fn pad_to(out: &mut Vec<u8>, unit: usize) {
    while !out.len().is_multiple_of(unit) {
        out.push(0);
    }
}

/// One cpio entry as read.
pub struct CpioEntry<'a> {
    pub name: &'a [u8],
    pub mode: u32,
    pub mtime: u32,
    pub body: &'a [u8],
}

/// Reads newc entries one at a time up to `TRAILER!!!`.
pub struct CpioReader<'a> {
    data: &'a [u8],
    pos: usize,
}

impl<'a> CpioReader<'a> {
    pub fn new(data: &'a [u8]) -> Self {
        CpioReader { data, pos: 0 }
    }

    /// The next entry; None after the trailer.
    #[allow(clippy::should_implement_trait)]
    pub fn next(&mut self) -> Result<Option<CpioEntry<'a>>, Invalid> {
        let data = self.data;
        let n = data.len();
        let h = data.get(self.pos..self.pos + 110).ok_or(Invalid)?;
        if &h[..6] != b"070701" || !h[6..].iter().all(u8::is_ascii_hexdigit) {
            return Err(Invalid);
        }
        let field = |k: usize| {
            h[6 + 8 * k..14 + 8 * k].iter().fold(0u32, |v, &c| v << 4 | (c as char).to_digit(16).expect("hex"))
        };
        let (mode, mtime, filesize, namesize) = (field(1), field(5), field(6) as usize, field(11) as usize);
        if namesize == 0 || self.pos + 110 + namesize > n {
            return Err(Invalid);
        }
        let name = &data[self.pos + 110..self.pos + 110 + namesize - 1];
        self.pos += 110 + namesize;
        self.pos = self.pos.next_multiple_of(4);
        if name == b"TRAILER!!!" {
            return Ok(None);
        }
        if self.pos + filesize > n {
            return Err(Invalid);
        }
        let body = &data[self.pos..self.pos + filesize];
        self.pos += filesize;
        self.pos = self.pos.next_multiple_of(4);
        Ok(Some(CpioEntry { name, mode, mtime, body }))
    }
}

// ---------------------------------------------------------------- extraction

/// Removes an existing non-directory at p (extraction replaces it).
fn remove_nondir(p: &[u8]) -> io::Result<()> {
    let end = p.iter().rposition(|&b| b != b'/').map_or(0, |i| i + 1);
    let q = if end == 0 { p } else { &p[..end] };
    match fsx::lstat(q) {
        Err(e) if e.kind() == ErrorKind::NotFound => Ok(()),
        Err(e) => Err(e),
        Ok(m) if m.is_dir() => Ok(()),
        Ok(_) => std::fs::remove_file(path(q)),
    }
}

/// Directories extracted so far with their modification times; their
/// times are set by `finish_dirs` after their contents.
pub type Dirs = Vec<(Vec<u8>, i64)>;

/// A member to extract: `mode & 07777` gives the permission bits.
pub struct Extract<'a> {
    pub name: &'a [u8],
    pub kind: Kind,
    pub mode: u64,
    pub mtime: i64,
    pub data: &'a [u8],
    pub link: &'a [u8],
}

/// Creates one member (spec/full.md 8). `mode & 07777` gives the
/// permission bits; `make_parents` creates missing parent directories.
pub fn extract_member(m: &Extract, make_parents: bool, dirs: &mut Dirs) -> io::Result<()> {
    use std::os::unix::fs::DirBuilderExt;
    let Extract { name, kind, mode, mtime, data, link } = *m;
    let bits = (mode & 0o7777) as u32;
    if make_parents {
        let end = name.iter().rposition(|&b| b != b'/').map_or(0, |i| i + 1);
        if let Some(k) = name[..end].iter().rposition(|&b| b == b'/') {
            if k > 0 {
                std::fs::DirBuilder::new().recursive(true).mode(0o777).create(path(&name[..k]))?;
            }
        }
    }
    match kind {
        Kind::Dir => {
            if let Err(e) = fsx::make_dir(name, 0o777) {
                if !(e.kind() == ErrorKind::AlreadyExists && fsx::is_dir(name)) {
                    return Err(e);
                }
            }
            fsx::chmod(name, bits)?;
            dirs.push((name.to_vec(), mtime));
        }
        Kind::File => {
            remove_nondir(name)?;
            let mut f = fsx::open_write(name, true, 0o600, 0)?;
            f.write_all(data)?;
            f.set_permissions(std::fs::Permissions::from_mode(bits))?;
            drop(f);
            fsx::set_times(name, Some((mtime, 0)))?;
        }
        Kind::Link => {
            remove_nondir(name)?;
            std::os::unix::fs::symlink(OsStr::from_bytes(link), path(name))?;
        }
    }
    Ok(())
}

/// Sets the saved directory times, innermost (last extracted) first.
pub fn finish_dirs(dirs: &Dirs) {
    for (p, mtime) in dirs.iter().rev() {
        let _ = fsx::set_times(p, Some((*mtime, 0)));
    }
}
