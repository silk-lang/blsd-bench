//! patch [-p N] [-R] [-i PATCHFILE] [FILE] (spec/full.md 7)

use std::ffi::OsStr;
use std::io::ErrorKind;
use std::os::unix::ffi::OsStrExt;

use crate::shared::{diag, fsx, lines, numconv, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

struct BadPatch;

struct Hunk {
    s1: u64,
    c1: u64,
    old: Vec<Vec<u8>>,
    s2: u64,
    c2: u64,
    new: Vec<Vec<u8>>,
}

struct Section {
    old: Vec<u8>,
    new: Vec<u8>,
    hunks: Vec<Hunk>,
}

fn chomp(l: &[u8]) -> &[u8] {
    lines::content(l)
}

fn patch_name(rest: &[u8]) -> Vec<u8> {
    let c = chomp(rest);
    c.split(|&b| b == b'\t').next().unwrap_or(b"").to_vec()
}

/// 1 to 18 digits at the start of s: (value, rest).
fn number(s: &[u8]) -> Option<(u64, &[u8])> {
    let n = s.iter().take_while(|b| b.is_ascii_digit()).count();
    Some((numconv::parse_count(&s[..n])?, &s[n..]))
}

/// `S[,C]` at the start of s: (start, count, rest).
fn range(s: &[u8]) -> Option<(u64, u64, &[u8])> {
    let (start, rest) = number(s)?;
    match rest.strip_prefix(b",") {
        Some(r) => {
            let (count, rest) = number(r)?;
            Some((start, count, rest))
        }
        None => Some((start, 1, rest)),
    }
}

/// `@@ -S1[,C1] +S2[,C2] @@` optionally followed by a space and text,
/// then an optional LF.
fn hunk_header(line: &[u8]) -> Option<(u64, u64, u64, u64)> {
    let rest = line.strip_prefix(b"@@ -")?;
    let (s1, c1, rest) = range(rest)?;
    let rest = rest.strip_prefix(b" +")?;
    let (s2, c2, rest) = range(rest)?;
    let rest = rest.strip_prefix(b" @@")?;
    let rest = rest.strip_suffix(b"\n").unwrap_or(rest);
    if !rest.is_empty() && (rest[0] != b' ' || rest.contains(&b'\n')) {
        return None;
    }
    Some((s1, c1, s2, c2))
}

/// Which lists the last line went to.
#[derive(Clone, Copy)]
enum Last {
    None,
    Both,
    Old,
    New,
}

fn no_newline(last: Last, old: &mut [Vec<u8>], new: &mut [Vec<u8>]) -> Result<(), BadPatch> {
    let strip = |l: &mut [Vec<u8>]| {
        if let Some(x) = l.last_mut() {
            x.pop();
        }
    };
    match last {
        Last::None => return Err(BadPatch),
        Last::Both => {
            strip(old);
            strip(new);
        }
        Last::Old => strip(old),
        Last::New => strip(new),
    }
    Ok(())
}

fn parse_hunk(all: &[&[u8]], mut i: usize) -> Result<(Hunk, usize), BadPatch> {
    let (s1, c1, s2, c2) = hunk_header(all[i]).ok_or(BadPatch)?;
    let (mut old, mut new) = (Vec::new(), Vec::new());
    let (mut need_o, mut need_n) = (c1, c2);
    let mut last = Last::None;
    i += 1;
    while need_o > 0 || need_n > 0 {
        let l = *all.get(i).ok_or(BadPatch)?;
        let mark = l.first().copied();
        let mut text = chomp(l.get(1..).unwrap_or(b"")).to_vec();
        text.push(b'\n');
        match mark {
            Some(b' ') if need_o > 0 && need_n > 0 => {
                old.push(text.clone());
                new.push(text);
                need_o -= 1;
                need_n -= 1;
                last = Last::Both;
            }
            Some(b'-') if need_o > 0 => {
                old.push(text);
                need_o -= 1;
                last = Last::Old;
            }
            Some(b'+') if need_n > 0 => {
                new.push(text);
                need_n -= 1;
                last = Last::New;
            }
            Some(b'\\') => {
                no_newline(last, &mut old, &mut new)?;
                last = Last::None;
            }
            _ => return Err(BadPatch),
        }
        i += 1;
    }
    if all.get(i).is_some_and(|l| l.first() == Some(&b'\\')) {
        no_newline(last, &mut old, &mut new)?;
        i += 1;
    }
    Ok((Hunk { s1, c1, old, s2, c2, new }, i))
}

fn parse_patch(data: &[u8]) -> Result<Vec<Section>, BadPatch> {
    let all: Vec<&[u8]> = lines::split(data).collect();
    let mut sections = Vec::new();
    let mut i = 0;
    while i < all.len() {
        if all[i].starts_with(b"--- ") && all.get(i + 1).is_some_and(|l| l.starts_with(b"+++ ")) {
            let (old, new) = (patch_name(&all[i][4..]), patch_name(&all[i + 1][4..]));
            i += 2;
            let mut hunks = Vec::new();
            while i < all.len() && all[i].starts_with(b"@@") {
                let (h, next) = parse_hunk(&all, i)?;
                hunks.push(h);
                i = next;
            }
            if hunks.is_empty() {
                return Err(BadPatch);
            }
            sections.push(Section { old, new, hunks });
        } else {
            i += 1;
        }
    }
    if sections.is_empty() {
        return Err(BadPatch);
    }
    Ok(sections)
}

fn strip_components(mut name: &[u8], n: u64) -> &[u8] {
    for _ in 0..n {
        let Some(j) = name.iter().position(|&b| b == b'/') else { return b"" };
        name = &name[j..];
        while name.first() == Some(&b'/') {
            name = &name[1..];
        }
    }
    name
}

fn split_lines(data: &[u8]) -> Vec<Vec<u8>> {
    lines::split(data).map(<[u8]>::to_vec).collect()
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"Rp:i:")?;
    let strip = p.number(b'p', 0, numconv::parse_count)?;
    let ops = p.operands(0, 1)?;
    let pop = p.value(b'i').unwrap_or(b"-");
    let data = stream::read_input(pop)?;
    let sections = parse_patch(&data).map_err(|_| diag::data_error(pop))?;
    let reverse = p.has(b'R');
    let (mut failed, mut missing) = (false, false);
    for sec in &sections {
        let target: Vec<u8> = match ops.first() {
            Some(t) => t.clone(),
            None => strip_components(if sec.new != b"/dev/null" { &sec.new } else { &sec.old }, strip).to_vec(),
        };
        let mut text = match stream::open(&target).and_then(|mut input| stream::read_all(&mut input)) {
            Ok(d) => split_lines(&d),
            Err(e) if e.kind() == ErrorKind::NotFound && sec.old == b"/dev/null" => Vec::new(),
            Err(e) => {
                diag::file_error(&target, &e);
                missing = true;
                continue;
            }
        };
        stream::out(&[&b"patching file "[..], &target, b"\n"].concat());
        let (mut delta, mut last_off) = (0i64, 0i64);
        for (k, h) in sec.hunks.iter().enumerate() {
            let k = k + 1;
            let (s1, c1, old, new) =
                if reverse { (h.s2, h.c2, &h.new, &h.old) } else { (h.s1, h.c1, &h.old, &h.new) };
            let stated = if c1 > 0 { s1 as i64 } else { s1 as i64 + 1 };
            let base = stated + delta;
            let guess = base + last_off;
            let hi = text.len() as i64 - old.len() as i64 + 1;
            let fits = |l: i64| {
                1 <= l && l <= hi && {
                    let at = (l - 1) as usize;
                    text[at..at + old.len()] == old[..]
                }
            };
            let mut found = None;
            let mut d = 0i64;
            while guess + d <= hi || guess - d >= 1 {
                if fits(guess + d) {
                    found = Some(guess + d);
                } else if d > 0 && fits(guess - d) {
                    found = Some(guess - d);
                }
                if found.is_some() {
                    break;
                }
                d += 1;
            }
            let Some(at) = found else {
                stream::out(format!("Hunk #{k} FAILED at {s1}.\n").as_bytes());
                failed = true;
                continue;
            };
            let off = at - base;
            if off != 0 {
                let unit = if off.abs() == 1 { "line" } else { "lines" };
                stream::out(format!("Hunk #{k} succeeded at {at} (offset {off} {unit}).\n").as_bytes());
            }
            let start = (at - 1) as usize;
            text.splice(start..start + old.len(), new.iter().cloned());
            delta += new.len() as i64 - old.len() as i64;
            last_off = off;
        }
        let result = text.concat();
        if sec.new == b"/dev/null" && result.is_empty() {
            if let Err(e) = std::fs::remove_file(OsStr::from_bytes(&target)) {
                diag::file_error(&target, &e);
                missing = true;
            }
        } else if !fsx::put_file(&target, &result) {
            missing = true;
        }
    }
    Ok(if missing {
        2
    } else if failed {
        1
    } else {
        0
    })
}
