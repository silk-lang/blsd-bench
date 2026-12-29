//! PAM subset reader and writer (spec/m1.md section 1) and diagnostics.

use std::ffi::OsStr;
use std::fs::File;
use std::io::{ErrorKind, Write};
use std::os::unix::ffi::OsStrExt;

use crate::view::View;

pub const MAX_DIM: u32 = 16384;
pub const MAX_AREA: u64 = 64_000_000;

pub const EXIT_USAGE: i32 = 2;
pub const EXIT_INPUT: i32 = 3;
pub const EXIT_IO: i32 = 4;
pub const EXIT_UNSUPPORTED: i32 = 5;
pub const EXIT_GUARD: i32 = 6;

/// A failure: one diagnostic line (without the `imgb: error: ` prefix and
/// LF) and the exit code (spec/m1.md section 4).
pub struct Fail {
    pub line: Vec<u8>,
    pub code: i32,
}

fn cat(parts: &[&[u8]]) -> Vec<u8> {
    parts.concat()
}

impl Fail {
    pub fn usage(msg: &str, arg: &[u8]) -> Fail {
        Fail { line: cat(&[b"usage: ", msg.as_bytes(), arg]), code: EXIT_USAGE }
    }
    pub fn input(path: &[u8], msg: &str) -> Fail {
        Fail { line: cat(&[b"input: ", path, b": ", msg.as_bytes()]), code: EXIT_INPUT }
    }
    pub fn io(path: &[u8], what: &str) -> Fail {
        Fail { line: cat(&[b"io: ", path, b": ", what.as_bytes()]), code: EXIT_IO }
    }
    pub fn memory() -> Fail {
        Fail { line: b"memory: out of memory".to_vec(), code: EXIT_IO }
    }
    pub fn unsupported(op: &str) -> Fail {
        Fail { line: cat(&[b"unsupported: --impl vector for ", op.as_bytes()]), code: EXIT_UNSUPPORTED }
    }
    pub fn guard(name: &str, index: usize) -> Fail {
        Fail { line: format!("guard: {} byte {} changed", name, index).into_bytes(), code: EXIT_GUARD }
    }

    /// Writes the diagnostic to stderr in one write and returns the exit code.
    pub fn report(&self) -> i32 {
        let msg = cat(&[b"imgb: error: ", &self.line, b"\n"]);
        let _ = std::io::stderr().write_all(&msg);
        self.code
    }
}

/// A file as read, with the pixels at `file[off..]`.
pub struct Image {
    pub file: Vec<u8>,
    pub off: usize,
    pub width: usize,
    pub height: usize,
}

impl Image {
    pub fn view(&self) -> View<'_> {
        View { data: &self.file[self.off..], width: self.width, height: self.height, stride: self.width * 4 }
    }
}

fn matches(d: &[u8], pos: &mut usize, lit: &[u8]) -> bool {
    if d.len() - *pos < lit.len() || &d[*pos..*pos + lit.len()] != lit {
        return false;
    }
    *pos += lit.len();
    true
}

/// Value field: "0" or 1..9 digits without a leading zero, then LF.
fn value(d: &[u8], pos: &mut usize) -> Option<u32> {
    let start = *pos;
    let mut p = start;
    let mut v: u32 = 0;
    while p < d.len() && d[p].is_ascii_digit() {
        if p - start >= 9 {
            return None;
        }
        v = v * 10 + (d[p] - b'0') as u32;
        p += 1;
    }
    let nd = p - start;
    if nd == 0 || p >= d.len() || d[p] != b'\n' {
        return None;
    }
    if nd > 1 && d[start] == b'0' {
        return None;
    }
    *pos = p + 1;
    Some(v)
}

/// Returns (width, height, pixel offset) or the spec message.
fn parse(d: &[u8]) -> Result<(u32, u32, usize), &'static str> {
    let mut pos = 0;
    if !matches(d, &mut pos, b"P7\n") {
        return Err("not a PAM file");
    }
    const BAD: &str = "unsupported header";
    if !matches(d, &mut pos, b"WIDTH ") {
        return Err(BAD);
    }
    let w = value(d, &mut pos).ok_or(BAD)?;
    if !matches(d, &mut pos, b"HEIGHT ") {
        return Err(BAD);
    }
    let h = value(d, &mut pos).ok_or(BAD)?;
    if !matches(d, &mut pos, b"DEPTH 4\n")
        || !matches(d, &mut pos, b"MAXVAL 255\n")
        || !matches(d, &mut pos, b"TUPLTYPE RGB_ALPHA\n")
        || !matches(d, &mut pos, b"ENDHDR\n")
    {
        return Err(BAD);
    }
    if w == 0 || w > MAX_DIM || h == 0 || h > MAX_DIM {
        return Err("dimension out of range");
    }
    if w as u64 * h as u64 > MAX_AREA {
        return Err("image too large");
    }
    let n = w as u64 * h as u64 * 4;
    let r = (d.len() - pos) as u64;
    if r < n {
        return Err("truncated pixel data");
    }
    if r > n {
        return Err("trailing data");
    }
    Ok((w, h, pos))
}

/// Reads and validates `path` (the argument exactly as given).
pub fn read(path: &[u8]) -> Result<Image, Fail> {
    let file = match std::fs::read(OsStr::from_bytes(path)) {
        Ok(f) => f,
        Err(e) if e.kind() == ErrorKind::OutOfMemory => return Err(Fail::memory()),
        Err(_) => return Err(Fail::io(path, "cannot read")),
    };
    match parse(&file) {
        Ok((w, h, off)) => Ok(Image { file, off, width: w as usize, height: h as usize }),
        Err(msg) => Err(Fail::input(path, msg)),
    }
}

/// Creates/truncates `path` and writes `a` then `b` through one file.
pub fn write_all(path: &[u8], a: &[u8], b: &[u8]) -> Result<(), Fail> {
    let fail = || Fail::io(path, "cannot write");
    let mut f = File::create(OsStr::from_bytes(path)).map_err(|_| fail())?;
    f.write_all(a).map_err(|_| fail())?;
    f.write_all(b).map_err(|_| fail())?;
    Ok(())
}

/// Writes a PAM file; `pixels` is the contiguous `width * height * 4` bytes.
pub fn write(path: &[u8], width: usize, height: usize, pixels: &[u8]) -> Result<(), Fail> {
    let hdr = format!("P7\nWIDTH {}\nHEIGHT {}\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", width, height);
    write_all(path, hdr.as_bytes(), &pixels[..width * height * 4])
}
