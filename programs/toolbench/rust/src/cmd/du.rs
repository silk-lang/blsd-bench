//! du [-a] [-s] [PATH]... (spec/standard.md): apparent sizes in bytes.

use std::fs::Metadata;
use std::os::unix::fs::MetadataExt;

use crate::shared::diag;
use crate::shared::fsx::{self, Kind};
use crate::shared::opts;
use crate::shared::stream;

struct Du {
    all: bool,
    summary: bool,
    status: i32,
}

impl Du {
    fn put(size: u64, path: &[u8]) {
        stream::out_u64(size);
        stream::out_byte(b'\t');
        stream::out(path);
        stream::out_byte(b'\n');
    }

    /// The size of path, printing it (post-order) where the options say so.
    fn walk(&mut self, path: &mut Vec<u8>, m: &Metadata, top: bool) -> u64 {
        let kind = fsx::kind(m);
        if kind != Kind::Directory {
            let size = if matches!(kind, Kind::Regular | Kind::Symlink) { m.size() } else { 0 };
            if top || self.all {
                Self::put(size, path);
            }
            return size;
        }
        let mut total = 0;
        match fsx::list_dir_or_report(path) {
            None => self.status = 2,
            Some(names) => {
                for name in names {
                    let len = fsx::push_name(path, &name);
                    match fsx::lstat_or_report(path) {
                        Some(m) => total += self.walk(path, &m, false),
                        None => self.status = 2,
                    }
                    path.truncate(len);
                }
            }
        }
        if top || !self.summary {
            Self::put(total, path);
        }
        total
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"as")?;
    let mut du = Du { all: p.has(b'a'), summary: p.has(b's'), status: 0 };
    if du.all && du.summary {
        return Err(diag::usage("conflicting options", b""));
    }
    let dot = [b".".to_vec()];
    let ops = match p.operands(0, usize::MAX)? {
        [] => &dot[..],
        ops => ops,
    };
    for op in ops {
        match fsx::lstat_or_report(op) {
            Some(m) => {
                du.walk(&mut op.clone(), &m, true);
            }
            None => du.status = 2,
        }
    }
    Ok(du.status)
}
