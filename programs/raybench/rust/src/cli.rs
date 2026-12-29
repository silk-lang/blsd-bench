//! Command line parsing (spec m1.2, m2.1) and error reporting.

use std::ffi::{OsStr, OsString};
use std::path::PathBuf;

pub const EXIT_USAGE: i32 = 2;
pub const EXIT_PARSE: i32 = 3;
pub const EXIT_IO: i32 = 4;

pub enum CliError {
    Usage(String),
    Parse { path: String, line: usize, msg: String },
    Io { path: String, msg: String },
}

impl CliError {
    pub fn exit_code(&self) -> i32 {
        match self {
            CliError::Usage(_) => EXIT_USAGE,
            CliError::Parse { .. } => EXIT_PARSE,
            CliError::Io { .. } => EXIT_IO,
        }
    }

    pub fn line(&self) -> String {
        match self {
            CliError::Usage(m) => format!("rayb: error: usage: {}", m),
            CliError::Parse { path, line, msg } => format!("rayb: error: parse: {}:{}: {}", path, line, msg),
            CliError::Io { path, msg } => format!("rayb: error: io: {}: {}", path, msg),
        }
    }
}

pub struct RenderArgs {
    pub scene: PathBuf,
    pub out: PathBuf,
    pub workers: u32,
    pub spp: u32,
    pub depth: u32,
    pub seed: u64,
    pub stats: bool,
    pub timings: bool,
}

pub struct BuildArgs {
    pub scene: PathBuf,
    pub out: PathBuf,
    pub stats: bool,
    pub timings: bool,
}

pub struct TraceArgs {
    pub scene: PathBuf,
    pub rays: PathBuf,
    pub out: PathBuf,
    pub brute: bool,
    pub stats: bool,
    pub timings: bool,
}

pub enum Command {
    Render(RenderArgs),
    Build(BuildArgs),
    Trace(TraceArgs),
}

fn usage<T>(msg: String) -> Result<T, CliError> {
    Err(CliError::Usage(msg))
}

/// ASCII decimal digits only, at most 20, range-checked.
fn parse_uint(s: &OsStr, lo: u64, hi: u64, opt: &str) -> Result<u64, CliError> {
    let b = s.as_encoded_bytes();
    if b.is_empty() || b.len() > 20 || !b.iter().all(u8::is_ascii_digit) {
        return usage(format!("bad value for {}", opt));
    }
    let mut v: u128 = 0;
    for &c in b {
        v = v * 10 + (c - b'0') as u128;
    }
    if v < lo as u128 || v > hi as u128 {
        return usage(format!("value out of range for {}", opt));
    }
    Ok(v as u64)
}

#[derive(Clone, Copy, PartialEq)]
enum Kind {
    Path,
    Flag,
    Uint(u64, u64),
    Mode,
}

/// Options accepted by a command.
fn options(cmd: &str) -> &'static [(&'static str, Kind)] {
    match cmd {
        "render" => &[
            ("--out", Kind::Path),
            ("--workers", Kind::Uint(1, 64)),
            ("--spp", Kind::Uint(1, 1024)),
            ("--depth", Kind::Uint(0, 16)),
            ("--seed", Kind::Uint(0, u64::MAX)),
            ("--stats", Kind::Flag),
            ("--timings", Kind::Flag),
        ],
        "build" => &[("--out", Kind::Path), ("--stats", Kind::Flag), ("--timings", Kind::Flag)],
        _ => &[("--out", Kind::Path), ("--mode", Kind::Mode), ("--stats", Kind::Flag), ("--timings", Kind::Flag)],
    }
}

enum Val {
    Path(PathBuf),
    Flag,
    Uint(u64),
    Brute(bool),
}

pub fn parse_args(argv: &[OsString]) -> Result<Command, CliError> {
    if argv.is_empty() {
        return usage("rayb render|build|trace ...".to_string());
    }
    let cmd = match argv[0].to_str() {
        Some(c @ ("render" | "build" | "trace")) => c,
        _ => return usage(format!("unknown command {}", argv[0].to_string_lossy())),
    };
    let npos = if cmd == "trace" { 2 } else { 1 };
    let a = &argv[1..];
    if a.len() < npos || a[..npos].iter().any(|p| p.as_encoded_bytes().starts_with(b"--")) {
        return usage(format!("{} needs {} path argument(s)", cmd, npos));
    }
    let spec = options(cmd);
    let mut vals: Vec<Option<Val>> = spec.iter().map(|_| None).collect();
    let mut i = npos;
    while i < a.len() {
        let k = a[i].to_string_lossy().into_owned();
        let slot = match a[i].to_str().and_then(|s| spec.iter().position(|(n, _)| *n == s)) {
            Some(s) => s,
            None => return usage(format!("unknown option {}", k)),
        };
        if vals[slot].is_some() {
            return usage(format!("duplicate option {}", k));
        }
        let kind = spec[slot].1;
        if kind == Kind::Flag {
            vals[slot] = Some(Val::Flag);
            i += 1;
            continue;
        }
        if i + 1 >= a.len() {
            return usage(format!("missing value for {}", k));
        }
        let v = &a[i + 1];
        vals[slot] = Some(match kind {
            Kind::Path => Val::Path(PathBuf::from(v)),
            Kind::Uint(lo, hi) => Val::Uint(parse_uint(v, lo, hi, &k)?),
            Kind::Mode => match v.to_str() {
                Some("bvh") => Val::Brute(false),
                Some("brute") => Val::Brute(true),
                _ => return usage(format!("bad value for {}", k)),
            },
            Kind::Flag => unreachable!(),
        });
        i += 2;
    }
    let mut get = |name: &str| -> Option<Val> {
        let slot = spec.iter().position(|(n, _)| *n == name)?;
        vals[slot].take()
    };
    let out = match get("--out") {
        Some(Val::Path(p)) => p,
        _ => return usage("--out is required".to_string()),
    };
    let stats = get("--stats").is_some();
    let timings = get("--timings").is_some();
    let scene = PathBuf::from(&a[0]);
    let uint = |v: Option<Val>, d: u64| match v {
        Some(Val::Uint(x)) => x,
        _ => d,
    };
    Ok(match cmd {
        "render" => Command::Render(RenderArgs {
            scene,
            out,
            workers: uint(get("--workers"), 1) as u32,
            spp: uint(get("--spp"), 1) as u32,
            depth: uint(get("--depth"), 0) as u32,
            seed: uint(get("--seed"), 1),
            stats,
            timings,
        }),
        "build" => Command::Build(BuildArgs { scene, out, stats, timings }),
        _ => Command::Trace(TraceArgs {
            scene,
            rays: PathBuf::from(&a[1]),
            out,
            brute: matches!(get("--mode"), Some(Val::Brute(true))),
            stats,
            timings,
        }),
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn args(s: &[&str]) -> Vec<OsString> {
        s.iter().map(OsString::from).collect()
    }

    fn code(s: &[&str]) -> i32 {
        match parse_args(&args(s)) {
            Ok(_) => 0,
            Err(e) => e.exit_code(),
        }
    }

    #[test]
    fn commands() {
        assert_eq!(code(&["render", "s", "--out", "o", "--stats"]), 0);
        assert_eq!(code(&["build", "s", "--out", "o", "--stats"]), 0);
        assert_eq!(code(&["build", "s", "--out", "o", "--workers", "2"]), 2);
        assert_eq!(code(&["build", "s", "--out", "o", "--stats", "--stats"]), 2);
        assert_eq!(code(&["trace", "s", "--out", "o"]), 2);
        assert_eq!(code(&["trace", "s", "r", "--out", "o", "--mode", "fast"]), 2);
        assert_eq!(code(&["trace", "s", "r", "--mode", "brute", "--out", "o"]), 0);
        assert_eq!(code(&["trace", "s", "r", "--mode"]), 2);
        assert_eq!(code(&["render", "s", "--stats", "x", "--out", "o"]), 2);
        assert_eq!(code(&["render", "s", "--out", "o", "--timings", "--stats"]), 0);
        assert_eq!(code(&["build", "s", "--timings", "--out", "o"]), 0);
        assert_eq!(code(&["trace", "s", "r", "--out", "o", "--timings"]), 0);
        assert_eq!(code(&["trace", "s", "r", "--out", "o", "--timings", "--timings"]), 2);
        assert_eq!(code(&["render", "s", "--out", "o", "--timings", "1"]), 2);
    }
}
