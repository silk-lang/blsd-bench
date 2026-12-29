//! dirname NAME (spec/standard.md)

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
    let name = &p.operands(1, 1)?[0][..];
    let trimmed = trim_slashes(name);
    let dir: &[u8] = if !name.is_empty() && trimmed.is_empty() {
        b"/"
    } else {
        match trimmed.iter().rposition(|&b| b == b'/') {
            None => b".",
            Some(i) => match trim_slashes(&trimmed[..i]) {
                b"" => b"/",
                d => d,
            },
        }
    };
    stream::out(dir);
    stream::out_byte(b'\n');
    Ok(0)
}
