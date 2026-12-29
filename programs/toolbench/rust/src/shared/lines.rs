//! Line iteration over an input of any line length. A line keeps its LF;
//! the last may lack one.

use std::io::Read;

use crate::shared::stream::{self, Input};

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
            if let Some(i) = self.buf[scan..self.end].iter().position(|&b| b == b'\n') {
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
pub fn split(data: &[u8]) -> impl Iterator<Item = &[u8]> {
    data.split_inclusive(|&b| b == b'\n')
}
