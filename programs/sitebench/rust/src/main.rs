//! Thin CLI: `siteb build SRC --out OUT --cache CACHE [--mode M] [--stats FILE]`.

use std::ffi::OsString;
use std::io::Write;
use std::os::unix::ffi::OsStrExt;
use std::path::PathBuf;
use std::process::ExitCode;

use siteb::diag::{Category, SiteError};
use siteb::site::{self, Mode, Options};

struct Args {
    opts: Options,
    stats: Option<PathBuf>,
}

fn parse_args(argv: &[OsString]) -> Option<Args> {
    if argv.len() < 2 || argv[0].as_bytes() != b"build" || argv[1].is_empty() {
        return None;
    }
    let src = PathBuf::from(&argv[1]);
    let (mut out, mut cache, mut mode, mut stats): (Option<&OsString>, Option<&OsString>, Option<&OsString>, Option<&OsString>) =
        (None, None, None, None);
    let mut i = 2;
    while i < argv.len() {
        let slot = match argv[i].as_bytes() {
            b"--out" => &mut out,
            b"--cache" => &mut cache,
            b"--mode" => &mut mode,
            b"--stats" => &mut stats,
            _ => return None,
        };
        if slot.is_some() || i + 1 >= argv.len() || argv[i + 1].is_empty() {
            return None;
        }
        *slot = Some(&argv[i + 1]);
        i += 2;
    }
    let mode = match mode.map(|m| m.as_bytes()) {
        None | Some(b"full") => Mode::Full,
        Some(b"incremental") => Mode::Incremental,
        Some(_) => return None,
    };
    Some(Args {
        opts: Options { src, out: PathBuf::from(out?), cache: PathBuf::from(cache?), mode },
        stats: stats.map(PathBuf::from),
    })
}

fn fail(e: &SiteError) -> ExitCode {
    let _ = std::io::stderr().write_all(&e.line());
    ExitCode::from(if e.category == Category::Usage { 2 } else { 1 })
}

fn main() -> ExitCode {
    let argv: Vec<OsString> = std::env::args_os().skip(1).collect();
    let Some(args) = parse_args(&argv) else {
        return fail(&SiteError::new(Category::Usage, b"-", 0));
    };
    match site::build(&args.opts) {
        Ok(stats) => {
            if let Some(p) = &args.stats {
                if std::fs::write(p, stats.text()).is_err() {
                    return fail(&SiteError::new(Category::Io, p.as_os_str().as_bytes(), 0));
                }
            }
            ExitCode::SUCCESS
        }
        Err(e) => fail(&e),
    }
}
