//! uudecode [-o OUTFILE] [FILE] (spec/full.md 5)

use std::io::Write;
use std::os::unix::fs::PermissionsExt;

use crate::shared::{archive, diag, fsx, lines, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

/// `begin MODE NAME`: (mode & 0777, name).
fn begin_line(line: &[u8]) -> Option<(u32, &[u8])> {
    let rest = line.strip_prefix(b"begin ")?;
    let digits = rest.iter().take_while(|c| (b'0'..=b'7').contains(c)).count();
    if digits == 0 || rest.get(digits) != Some(&b' ') || rest.len() < digits + 2 {
        return None;
    }
    let mode = rest[..digits].iter().fold(0u32, |v, &d| (v * 8 + u32::from(d - b'0')) & 0o777);
    Some((mode, &rest[digits + 1..]))
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"o:")?;
    let op = p.single_input()?;
    let data = stream::read_input(op)?;
    let all: Vec<&[u8]> = lines::split(&data).map(lines::content).collect();
    let bad = || diag::data_error(op);
    let (start, (mode, name)) = all.iter().enumerate().find_map(|(i, l)| Some((i, begin_line(l)?))).ok_or_else(bad)?;
    let mut out = Vec::new();
    let mut ended = false;
    for line in &all[start + 1..] {
        if *line == b"end" {
            ended = true;
            break;
        }
        let Some(&first) = line.first() else { continue };
        let n = usize::from(first.wrapping_sub(32) & 63);
        let need = n.div_ceil(3) * 4;
        if line.len() - 1 < need {
            return Err(bad());
        }
        let mut chunk = Vec::with_capacity(need / 4 * 3);
        for g in line[1..1 + need].chunks(4) {
            let [a, b, c, d] = [0, 1, 2, 3].map(|k| g[k].wrapping_sub(32) & 63);
            chunk.extend_from_slice(&[a << 2 | b >> 4, b << 4 | c >> 2, c << 6 | d]);
        }
        out.extend_from_slice(&chunk[..n]);
    }
    if !ended {
        return Err(bad());
    }
    let target = p.value(b'o');
    if target.is_none() && archive::unsafe_name(name) {
        return Err(bad());
    }
    if target == Some(b"-") {
        stream::out(&out);
        return Ok(0);
    }
    let path = target.unwrap_or(name);
    let written = fsx::open_write(path, true, 0o666, 0).and_then(|mut f| {
        f.set_permissions(std::fs::Permissions::from_mode(mode))?;
        f.write_all(&out)
    });
    if let Err(e) = written {
        diag::file_error(path, &e);
        return Err(2);
    }
    Ok(0)
}
