//! Opening inputs, buffered standard output and whole-file reads.
//!
//! Standard input and output use fds 0 and 1 directly (not std's Stdin and
//! Stdout, which buffer and treat a bad descriptor as success). Every
//! `Err(status)` means a diagnostic has already been printed.

use std::cell::RefCell;
use std::ffi::OsStr;
use std::fs::File;
use std::io::{self, ErrorKind, Read, Write};
use std::mem::ManuallyDrop;
use std::os::fd::FromRawFd;
use std::os::unix::ffi::OsStrExt;
use std::process;

use crate::shared::diag;

const OUT_CAP: usize = 65536;
pub const CHUNK: usize = 65536;

/// Standard output, with the bytes that are not written yet.
struct Output {
    buf: [u8; OUT_CAP],
    used: usize,
}

thread_local! {
    static OUT: RefCell<Output> = const { RefCell::new(Output { buf: [0; OUT_CAP], used: 0 }) };
}

impl Output {
    fn flush(&mut self) {
        drain(&self.buf[..self.used]);
        self.used = 0;
    }
}

fn fd_file(fd: i32) -> ManuallyDrop<File> {
    // SAFETY: fds 0 and 1 belong to the process; ManuallyDrop never closes them.
    ManuallyDrop::new(unsafe { File::from_raw_fd(fd) })
}

/// Writes straight to fd 1. A broken pipe kills the process (SIGPIPE is
/// restored to its default); any other failure is "write error", exit 2.
fn drain(bytes: &[u8]) {
    if !bytes.is_empty() && fd_file(1).write_all(bytes).is_err() {
        diag::error(b"write error");
        process::exit(2);
    }
}

/// Appends bytes to buffered standard output.
pub fn out(bytes: &[u8]) {
    OUT.with_borrow_mut(|o| {
        if bytes.len() > OUT_CAP - o.used {
            o.flush();
        }
        if bytes.len() >= OUT_CAP {
            drain(bytes);
        } else {
            o.buf[o.used..][..bytes.len()].copy_from_slice(bytes);
            o.used += bytes.len();
        }
    });
}

pub fn out_byte(b: u8) {
    OUT.with_borrow_mut(|o| {
        if o.used == OUT_CAP {
            o.flush();
        }
        o.buf[o.used] = b;
        o.used += 1;
    });
}

/// n copies of byte b.
pub fn out_repeat(b: u8, mut n: u64) {
    let block = [b; 256];
    while n > 0 {
        let k = n.min(block.len() as u64) as usize;
        out(&block[..k]);
        n -= k as u64;
    }
}

/// Decimal digits of v.
pub fn out_u64(v: u64) {
    out_u64_width(v, 0);
}

/// Decimal digits of v right-aligned with spaces in `width` columns
/// (wider numbers in full).
pub fn out_u64_width(mut v: u64, width: u64) {
    let mut tmp = [0u8; 20];
    let mut i = tmp.len();
    loop {
        i -= 1;
        tmp[i] = b'0' + (v % 10) as u8;
        v /= 10;
        if v == 0 {
            break;
        }
    }
    let digits = &tmp[i..];
    out_repeat(b' ', width.saturating_sub(digits.len() as u64));
    out(digits);
}

/// Writes everything buffered so far.
pub fn flush() {
    OUT.with_borrow_mut(Output::flush);
}

/// An open input: standard input (`-`, never closed) or a named file.
pub enum Input {
    Stdin(ManuallyDrop<File>),
    File(File),
}

impl Read for Input {
    /// read(2), retrying EINTR.
    fn read(&mut self, buf: &mut [u8]) -> io::Result<usize> {
        let f: &mut File = match self {
            Input::Stdin(f) => f,
            Input::File(f) => f,
        };
        loop {
            match f.read(buf) {
                Err(e) if e.kind() == ErrorKind::Interrupted => continue,
                r => return r,
            }
        }
    }

    /// Like that of the file, which knows how much memory it needs.
    fn read_to_end(&mut self, buf: &mut Vec<u8>) -> io::Result<usize> {
        match self {
            Input::Stdin(f) => f.read_to_end(buf),
            Input::File(f) => f.read_to_end(buf),
        }
    }
}

/// Opens an operand; `-` is standard input.
pub fn open(operand: &[u8]) -> io::Result<Input> {
    if operand == b"-" {
        return Ok(Input::Stdin(fd_file(0)));
    }
    File::open(OsStr::from_bytes(operand)).map(Input::File)
}

/// Prints the file diagnostic "OPERAND: REASON" for err.
pub fn file_error(operand: &[u8], err: &io::Error) {
    diag::file_error(operand, err);
}

/// Reports err for operand; returns the failure status 2.
pub fn fail(operand: &[u8], err: &io::Error) -> i32 {
    file_error(operand, err);
    2
}

/// Opens an operand, reporting a failure.
pub fn open_input(operand: &[u8]) -> Result<Input, i32> {
    open(operand).map_err(|e| fail(operand, &e))
}

/// Calls f with each chunk read from input, reporting a read error.
pub fn each_chunk(input: &mut Input, operand: &[u8], mut f: impl FnMut(&[u8])) -> Result<(), i32> {
    let mut buf = vec![0u8; CHUNK];
    loop {
        match input.read(&mut buf) {
            Ok(0) => return Ok(()),
            Ok(n) => f(&buf[..n]),
            Err(e) => return Err(fail(operand, &e)),
        }
    }
}

/// Reads an input to its end.
pub fn read_all(input: &mut Input) -> io::Result<Vec<u8>> {
    let mut buf = Vec::new();
    input.read_to_end(&mut buf)?;
    Ok(buf)
}

/// The whole contents of an operand, reporting a failure.
pub fn read_input(operand: &[u8]) -> Result<Vec<u8>, i32> {
    read_all(&mut open_input(operand)?).map_err(|e| fail(operand, &e))
}

/// Splits a byte stream into 16-byte lines for dump commands, replacing a
/// run of full lines equal to the previous one by a single `*` line.
#[derive(Default)]
pub struct Dump {
    line: Vec<u8>,
    prev: Option<[u8; 16]>,
    starred: bool,
    offset: u64,
}

impl Dump {
    /// Feeds data; render(offset, bytes) prints each line that is shown.
    pub fn feed(&mut self, mut data: &[u8], render: &mut impl FnMut(u64, &[u8])) {
        while !data.is_empty() {
            let k = (16 - self.line.len()).min(data.len());
            self.line.extend_from_slice(&data[..k]);
            data = &data[k..];
            if self.line.len() == 16 {
                self.emit(render);
            }
        }
    }

    fn emit(&mut self, render: &mut impl FnMut(u64, &[u8])) {
        let full: Option<[u8; 16]> = self.line.as_slice().try_into().ok();
        if full.is_some() && full == self.prev {
            if !self.starred {
                out(b"*\n");
                self.starred = true;
            }
        } else {
            self.starred = false;
            render(self.offset, &self.line);
            self.prev = full;
        }
        self.offset += self.line.len() as u64;
        self.line.clear();
    }

    /// Emits a final partial line; returns the total length.
    pub fn finish(mut self, render: &mut impl FnMut(u64, &[u8])) -> u64 {
        if !self.line.is_empty() {
            self.emit(render);
        }
        self.offset
    }
}
