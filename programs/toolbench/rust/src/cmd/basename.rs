//! basename NAME [SUFFIX] (spec/standard.md)

use crate::shared::opts;
use crate::shared::stream;

fn trim_slashes(s: &[u8]) -> &[u8] {
    &s[..s.iter().rposition(|&b| b != b'/').map_or(0, |i| i + 1)]
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(1, 2)?;
    let name = &ops[0][..];
    let trimmed = trim_slashes(name);
    let base: &[u8] = if name.is_empty() {
        b""
    } else if trimmed.is_empty() {
        b"/"
    } else {
        let base = &trimmed[trimmed.iter().rposition(|&b| b == b'/').map_or(0, |i| i + 1)..];
        match ops.get(1) {
            Some(sfx) if !sfx.is_empty() && base != &sfx[..] => base.strip_suffix(&sfx[..]).unwrap_or(base),
            _ => base,
        }
    };
    stream::out(base);
    stream::out_byte(b'\n');
    Ok(0)
}
