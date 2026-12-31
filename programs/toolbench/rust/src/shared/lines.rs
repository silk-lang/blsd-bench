//! Line iteration over an input of any line length. A line keeps its LF;
//! the last may lack one.

use std::ffi::{c_int, c_void};
use std::io::Read;

use crate::shared::stream::{self, Input};

extern "C" {
    fn memchr(data: *const c_void, byte: c_int, len: usize) -> *const c_void;
}

/// The index of the first byte b in data. The search of the C library is
/// many times faster than a loop over the bytes.
pub fn find_byte(data: &[u8], b: u8) -> Option<usize> {
    // SAFETY: memchr reads only the data.len() bytes of data.
    let at = unsafe { memchr(data.as_ptr().cast(), c_int::from(b), data.len()) };
    (!at.is_null()).then(|| at.addr() - data.as_ptr().addr())
}

pub struct Lines<'a, R = Input> {
    src: R,
    operand: &'a [u8],
    buf: Vec<u8>,
    start: usize,
    end: usize,
    eof: bool,
}

impl<'a> Lines<'a> {
    /// Opens operand (`-` is standard input), reporting a failure.
    pub fn open(operand: &'a [u8]) -> Result<Self, i32> {
        Ok(Lines::new(stream::open_input(operand)?, operand))
    }
}

impl<'a, R: Read> Lines<'a, R> {
    /// Lines of src; read errors are reported for operand.
    pub fn new(src: R, operand: &'a [u8]) -> Self {
        Lines { src, operand, buf: vec![0; stream::CHUNK], start: 0, end: 0, eof: false }
    }

    /// The next line (valid until the next call), None at end of input;
    /// Err(2) after reporting a read error.
    pub fn next_line(&mut self) -> Result<Option<&[u8]>, i32> {
        let mut scan = self.start;
        loop {
            if let Some(i) = find_byte(&self.buf[scan..self.end], b'\n') {
                let (s, e) = (self.start, scan + i + 1);
                self.start = e;
                return Ok(Some(&self.buf[s..e]));
            }
            if self.eof {
                let s = self.start;
                self.start = self.end;
                return Ok((s < self.end).then(|| &self.buf[s..self.end]));
            }
            // Make room: move the partial line to the front, grow if full.
            if self.start > 0 {
                self.buf.copy_within(self.start..self.end, 0);
                self.end -= self.start;
                self.start = 0;
            }
            if self.end == self.buf.len() {
                self.buf.resize(self.buf.len() * 2, 0);
            }
            scan = self.end;
            let got = self.src.read(&mut self.buf[self.end..]).map_err(|e| stream::fail(self.operand, &e))?;
            self.eof = got == 0;
            self.end += got;
        }
    }
}

/// A line's content: the line without its terminating LF.
pub fn content(line: &[u8]) -> &[u8] {
    line.strip_suffix(b"\n").unwrap_or(line)
}

/// The lines of in-memory data, each keeping its LF.
pub fn split(mut data: &[u8]) -> impl Iterator<Item = &[u8]> {
    std::iter::from_fn(move || {
        let len = find_byte(data, b'\n').map_or(data.len(), |i| i + 1);
        let (line, rest) = data.split_at(len);
        data = rest;
        (!line.is_empty()).then_some(line)
    })
}
