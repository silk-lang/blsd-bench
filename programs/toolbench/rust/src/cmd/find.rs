//! find [PATH]... [EXPRESSION] (spec/standard.md)

use std::fs::Metadata;
use std::os::unix::fs::MetadataExt;

use crate::shared::diag;
use crate::shared::fsx::{self, Kind};
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

enum Test<'a> {
    Name(&'a [u8]),
    Type(Kind),
    Empty,
}

/// Whether the glob pattern (spec/standard.md 1) matches the whole name.
fn glob(pat: &[u8], name: &[u8]) -> bool {
    let (mut pi, mut ni) = (0, 0);
    while pi < pat.len() {
        let mut c = pat[pi];
        if c == b'*' {
            while pi < pat.len() && pat[pi] == b'*' {
                pi += 1;
            }
            return pi == pat.len() || (ni..=name.len()).any(|k| glob(&pat[pi..], &name[k..]));
        }
        let Some(&n) = name.get(ni) else { return false };
        if c == b'?' {
            (pi, ni) = (pi + 1, ni + 1);
            continue;
        }
        if c == b'[' {
            if let Some((hit, end)) = bracket(&pat[pi..], n) {
                if !hit {
                    return false;
                }
                (pi, ni) = (pi + end + 1, ni + 1);
                continue;
            }
        }
        if c == b'\\' && pi + 1 < pat.len() {
            pi += 1;
            c = pat[pi];
        }
        if c != n {
            return false;
        }
        (pi, ni) = (pi + 1, ni + 1);
    }
    ni == name.len()
}

/// For a set starting at pat[0] = `[`: whether byte n matches and the
/// index of the closing `]`; None if the set is not closed.
fn bracket(pat: &[u8], n: u8) -> Option<(bool, usize)> {
    let mut end = 1;
    if matches!(pat.get(end), Some(b'!' | b'^')) {
        end += 1;
    }
    if pat.get(end) == Some(&b']') {
        end += 1;
    }
    end += pat.get(end..)?.iter().position(|&b| b == b']')?;
    let mut body = &pat[1..end];
    let neg = matches!(body.first(), Some(b'!' | b'^'));
    if neg {
        body = &body[1..];
    }
    let (mut hit, mut k) = (false, 0);
    while k < body.len() {
        if k + 2 < body.len() && body[k + 1] == b'-' {
            hit |= (body[k]..=body[k + 2]).contains(&n);
            k += 3;
        } else {
            hit |= body[k] == n;
            k += 1;
        }
    }
    Some((hit != neg, end))
}

/// The name an operand is matched by: its last component.
fn last_component(path: &[u8]) -> &[u8] {
    match path.iter().rposition(|&b| b != b'/') {
        None if path.is_empty() => b"",
        None => b"/",
        Some(e) => {
            let s = &path[..=e];
            &s[s.iter().rposition(|&b| b == b'/').map_or(0, |i| i + 1)..]
        }
    }
}

struct Find<'a> {
    tests: Vec<Test<'a>>,
    mindepth: u64,
    maxdepth: Option<u64>,
    status: i32,
}

impl Find<'_> {
    fn matches(&self, path: &[u8], name: &[u8], m: &Metadata) -> bool {
        self.tests.iter().all(|t| match t {
            Test::Name(pat) => glob(pat, name),
            Test::Type(k) => fsx::kind(m) == *k,
            Test::Empty => match fsx::kind(m) {
                Kind::Regular => m.size() == 0,
                Kind::Directory => fsx::list_dir(path).is_ok_and(|names| names.is_empty()),
                _ => false,
            },
        })
    }

    fn visit(&mut self, path: &mut Vec<u8>, name: &[u8], m: &Metadata, depth: u64) {
        if depth >= self.mindepth && self.matches(path, name, m) {
            stream::out(path);
            stream::out_byte(b'\n');
        }
        if fsx::kind(m) != Kind::Directory || self.maxdepth.is_some_and(|d| depth >= d) {
            return;
        }
        let Some(names) = fsx::list_dir_or_report(path) else {
            self.status = 2;
            return;
        };
        for n in names {
            let len = fsx::push_name(path, &n);
            match fsx::lstat_or_report(path) {
                Some(m) => self.visit(path, &n, &m, depth + 1),
                None => self.status = 2,
            }
            path.truncate(len);
        }
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let args = &args[1..];
    let k = args.iter().position(|a| a.starts_with(b"-")).unwrap_or(args.len());
    let dot = [b".".to_vec()];
    let paths = if k == 0 { &dot[..] } else { &args[..k] };
    let mut f = Find { tests: Vec::new(), mindepth: 0, maxdepth: None, status: 0 };
    let mut rest = args[k..].iter();
    while let Some(a) = rest.next() {
        match a.as_slice() {
            b"-print" => continue,
            b"-empty" => {
                f.tests.push(Test::Empty);
                continue;
            }
            b"-name" | b"-type" | b"-maxdepth" | b"-mindepth" => {}
            _ => return Err(opts::invalid_argument(a)),
        }
        let v = rest.next().ok_or_else(|| diag::usage("missing argument: ", a))?;
        match a.as_slice() {
            b"-name" => f.tests.push(Test::Name(v)),
            b"-type" => f.tests.push(Test::Type(match v.as_slice() {
                b"f" => Kind::Regular,
                b"d" => Kind::Directory,
                b"l" => Kind::Symlink,
                _ => return Err(opts::invalid_argument(v)),
            })),
            b"-maxdepth" => f.maxdepth = Some(numconv::parse_count(v).ok_or_else(|| opts::invalid_number(v))?),
            _ => f.mindepth = numconv::parse_count(v).ok_or_else(|| opts::invalid_number(v))?,
        }
    }
    for path in paths {
        match fsx::lstat_or_report(path) {
            Some(m) => f.visit(&mut path.clone(), last_component(path), &m, 0),
            None => f.status = 2,
        }
    }
    Ok(f.status)
}
