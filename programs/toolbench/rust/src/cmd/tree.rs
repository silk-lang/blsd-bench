//! tree [-a] [-d] [PATH] (spec/standard.md)

use crate::shared::fsx::{self, Kind};
use crate::shared::opts;
use crate::shared::stream;

struct Tree {
    all: bool,
    dirs_only: bool,
    dirs: u64,
    files: u64,
}

impl Tree {
    fn walk(&mut self, path: &[u8], prefix: &mut Vec<u8>) {
        let names = fsx::list_dir(path).unwrap_or_default();
        let shown: Vec<_> = names
            .into_iter()
            .filter(|n| self.all || !n.starts_with(b"."))
            .filter_map(|n| {
                let child = fsx::child(path, &n);
                let kind = fsx::kind(&fsx::lstat(&child).ok()?);
                (!self.dirs_only || kind == Kind::Directory).then_some((n, child, kind))
            })
            .collect();
        for (idx, (name, child, kind)) in shown.iter().enumerate() {
            let last = idx + 1 == shown.len();
            stream::out(prefix);
            stream::out(if last { "└── " } else { "├── " }.as_bytes());
            stream::out(name);
            if *kind == Kind::Symlink {
                stream::out(b" -> ");
                stream::out(&fsx::read_link(child).unwrap_or_default());
            }
            stream::out_byte(b'\n');
            if *kind == Kind::Directory {
                self.dirs += 1;
                let len = prefix.len();
                prefix.extend_from_slice(if last { "    " } else { "│   " }.as_bytes());
                self.walk(child, prefix);
                prefix.truncate(len);
            } else {
                self.files += 1;
            }
        }
    }

    fn summary(&self) {
        let plural = |n: u64, one: &str, many: &str| format!("{n} {}", if n == 1 { one } else { many });
        let mut text = format!("\n{}", plural(self.dirs, "directory", "directories"));
        if !self.dirs_only {
            text += &format!(", {}", plural(self.files, "file", "files"));
        }
        text.push('\n');
        stream::out(text.as_bytes());
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"ad")?;
    let root = p.operands(0, 1)?.first().map_or(&b"."[..], |r| r);
    let mut t = Tree { all: p.has(b'a'), dirs_only: p.has(b'd'), dirs: 0, files: 0 };
    stream::out(root);
    if !fsx::lstat(root).is_ok_and(|m| fsx::kind(&m) == Kind::Directory) {
        stream::out(b"  [error opening dir]\n");
        t.summary();
        return Ok(2);
    }
    stream::out_byte(b'\n');
    t.walk(root, &mut Vec::new());
    t.summary();
    Ok(0)
}
