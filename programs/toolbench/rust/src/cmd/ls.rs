//! ls [-a] [-l] [-d] [PATH]... (spec/standard.md)

use std::fs::Metadata;

use crate::shared::fsx::{self, Kind};
use crate::shared::opts;
use crate::shared::stream;

fn entry(path: &[u8], name: &[u8], m: &Metadata, long: bool) {
    if long {
        stream::out(&fsx::mode_string(m));
        stream::out_byte(b' ');
        match fsx::kind(m) {
            Kind::Directory => stream::out_byte(b'-'),
            _ => stream::out_u64(std::os::unix::fs::MetadataExt::size(m)),
        }
        stream::out_byte(b' ');
    }
    stream::out(name);
    if long && fsx::kind(m) == Kind::Symlink {
        stream::out(b" -> ");
        stream::out(&fsx::read_link(path).unwrap_or_default());
    }
    stream::out_byte(b'\n');
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"ald")?;
    let (all, long, as_files) = (p.has(b'a'), p.has(b'l'), p.has(b'd'));
    let dot = [b".".to_vec()];
    let ops = match p.operands(0, usize::MAX)? {
        [] => &dot[..],
        ops => ops,
    };
    let mut status = 0;
    let (mut files, mut dirs) = (Vec::new(), Vec::new());
    for op in ops {
        match fsx::lstat(op) {
            Ok(m) if fsx::kind(&m) == Kind::Directory && !as_files => dirs.push(op),
            Ok(m) => files.push((op, m)),
            Err(e) => status = stream::fail(op, &e),
        }
    }
    files.sort_by(|a, b| a.0.cmp(b.0));
    dirs.sort();
    for (op, m) in &files {
        entry(op, op, m, long);
    }
    let mut printed = !files.is_empty();
    for dir in dirs {
        if printed {
            stream::out_byte(b'\n');
        }
        printed = true;
        if ops.len() > 1 {
            stream::out(dir);
            stream::out(b":\n");
        }
        let Some(names) = fsx::list_dir_or_report(dir) else {
            status = 2;
            continue;
        };
        for name in names.iter().filter(|n| all || !n.starts_with(b".")) {
            let path = fsx::child(dir, name);
            match fsx::lstat_or_report(&path) {
                Some(m) => entry(&path, name, &m, long),
                None => status = 2,
            }
        }
    }
    Ok(status)
}
