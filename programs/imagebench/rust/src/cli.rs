//! Command line (spec/m1.md section 2): parsing algorithm, first error wins.

use crate::pam::{Fail, MAX_AREA, MAX_DIM};

pub const HELP: &str = "usage: imgb <command> <input>... --out PATH [options]
commands:
  gray IN           luma to R, G and B; keep alpha
  composite BG OV   overlay OV on the opaque background BG
  blur IN           5x5 binomial blur of every channel
  histogram IN      256-bin luma histogram as text
  resize IN         bilinear resize to --size WxH
  transpose IN      swap rows and columns
  pipeline IN       resize to --size WxH, blur, gray
  copy IN           copy the pixels (control)
options:
  --out PATH        output file (required)
  --size WxH        output size for resize and pipeline
  --impl KIND       portable (default) or vector
  --timings         print the processing time to stderr
";

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Cmd {
    Gray,
    Composite,
    Blur,
    Histogram,
    Resize,
    Transpose,
    Pipeline,
    Copy,
}

impl Cmd {
    pub fn name(self) -> &'static str {
        match self {
            Cmd::Gray => "gray",
            Cmd::Composite => "composite",
            Cmd::Blur => "blur",
            Cmd::Histogram => "histogram",
            Cmd::Resize => "resize",
            Cmd::Transpose => "transpose",
            Cmd::Pipeline => "pipeline",
            Cmd::Copy => "copy",
        }
    }

    fn from_name(s: &[u8]) -> Option<Cmd> {
        Some(match s {
            b"gray" => Cmd::Gray,
            b"composite" => Cmd::Composite,
            b"blur" => Cmd::Blur,
            b"histogram" => Cmd::Histogram,
            b"resize" => Cmd::Resize,
            b"transpose" => Cmd::Transpose,
            b"pipeline" => Cmd::Pipeline,
            b"copy" => Cmd::Copy,
            _ => return None,
        })
    }

    pub fn ninputs(self) -> usize {
        if self == Cmd::Composite {
            2
        } else {
            1
        }
    }

    pub fn sized(self) -> bool {
        matches!(self, Cmd::Resize | Cmd::Pipeline)
    }
}

pub struct Options {
    pub cmd: Cmd,
    pub inputs: Vec<Vec<u8>>,
    pub out: Vec<u8>,
    pub dw: usize,
    pub dh: usize,
    pub vector: bool,
    pub timings: bool,
    /// `--test-layout O:P` as (offset, padding).
    pub layout: Option<(usize, usize)>,
}

pub enum Parsed {
    Help,
    Run(Options),
}

/// [1-9][0-9]{0,4}
fn dim_field(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 5 || !(b'1'..=b'9').contains(&s[0]) {
        return None;
    }
    let mut r = 0u32;
    for &c in s {
        if !c.is_ascii_digit() {
            return None;
        }
        r = r * 10 + (c - b'0') as u32;
    }
    Some(r)
}

/// One or two decimal digits, value at most `max`.
fn small_field(s: &[u8], max: u32) -> Option<u32> {
    if s.is_empty() || s.len() > 2 {
        return None;
    }
    let mut r = 0u32;
    for &c in s {
        if !c.is_ascii_digit() {
            return None;
        }
        r = r * 10 + (c - b'0') as u32;
    }
    if r > max {
        None
    } else {
        Some(r)
    }
}

/// Splits at the first `sep`.
fn split_at_first(v: &[u8], sep: u8) -> Option<(&[u8], &[u8])> {
    let i = v.iter().position(|&c| c == sep)?;
    Some((&v[..i], &v[i + 1..]))
}

/// `args`: the arguments after the program name.
pub fn parse(args: &[Vec<u8>]) -> Result<Parsed, Fail> {
    if args.is_empty() {
        return Err(Fail::usage("missing command", b""));
    }
    let c = &args[0];
    if c == b"help" || c == b"--help" {
        return Ok(Parsed::Help);
    }
    let cmd = Cmd::from_name(c).ok_or_else(|| Fail::usage("unknown command ", c))?;
    let mut o = Options {
        cmd,
        inputs: Vec::new(),
        out: Vec::new(),
        dw: 0,
        dh: 0,
        vector: false,
        timings: false,
        layout: None,
    };
    let mut seen = [false; 5];
    let mut has_out = false;
    let mut has_size = false;
    let mut i = 1;
    while i < args.len() {
        let a = &args[i];
        i += 1;
        if a.starts_with(b"--") {
            let k = match a.as_slice() {
                b"--out" => 0,
                b"--size" if cmd.sized() => 1,
                b"--impl" => 2,
                b"--timings" => 3,
                b"--test-layout" => 4,
                _ => return Err(Fail::usage("unknown option ", a)),
            };
            if seen[k] {
                return Err(Fail::usage("duplicate option ", a));
            }
            seen[k] = true;
            if k == 3 {
                o.timings = true;
                continue;
            }
            if i >= args.len() {
                return Err(Fail::usage("missing value for ", a));
            }
            let v = &args[i];
            i += 1;
            match k {
                0 => {
                    if v.is_empty() {
                        return Err(Fail::usage("bad value for --out", b""));
                    }
                    o.out = v.clone();
                    has_out = true;
                }
                2 => match v.as_slice() {
                    b"portable" => o.vector = false,
                    b"vector" => o.vector = true,
                    _ => return Err(Fail::usage("bad value for --impl", b"")),
                },
                1 => {
                    let (w, h) = split_at_first(v, b'x')
                        .and_then(|(a, b)| Some((dim_field(a)?, dim_field(b)?)))
                        .ok_or_else(|| Fail::usage("bad value for --size", b""))?;
                    if w > MAX_DIM || h > MAX_DIM || w as u64 * h as u64 > MAX_AREA {
                        return Err(Fail::usage("value out of range for --size", b""));
                    }
                    o.dw = w as usize;
                    o.dh = h as usize;
                    has_size = true;
                }
                _ => {
                    let (off, pad) = split_at_first(v, b':')
                        .and_then(|(a, b)| Some((small_field(a, 31)?, small_field(b, 63)?)))
                        .ok_or_else(|| Fail::usage("bad value for --test-layout", b""))?;
                    o.layout = Some((off as usize, pad as usize));
                }
            }
            continue;
        }
        if o.inputs.len() == cmd.ninputs() {
            return Err(Fail::usage("unexpected argument ", a));
        }
        o.inputs.push(a.clone());
    }
    if o.inputs.len() < cmd.ninputs() {
        return Err(Fail::usage("missing input", b""));
    }
    if !has_out {
        return Err(Fail::usage("--out is required", b""));
    }
    if cmd.sized() && !has_size {
        return Err(Fail::usage("--size is required", b""));
    }
    Ok(Parsed::Run(o))
}
