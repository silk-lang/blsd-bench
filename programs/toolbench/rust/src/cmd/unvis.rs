//! unvis [FILE] (spec/full.md): decode vis output.

use crate::shared::diag;
use crate::shared::opts;
use crate::shared::stream;

fn decode(data: &[u8]) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(data.len());
    let mut i = 0;
    while i < data.len() {
        if data[i] != b'\\' {
            out.push(data[i]);
            i += 1;
            continue;
        }
        let byte = match *data.get(i + 1)? {
            b'\\' => b'\\',
            b'a' => 0x07,
            b'b' => 0x08,
            b'f' => 0x0c,
            b'v' => 0x0b,
            b'r' => 0x0d,
            b'0'..=b'7' => {
                let digits = data.get(i + 1..i + 4)?;
                if !digits.iter().all(|d| (b'0'..=b'7').contains(d)) {
                    return None;
                }
                let v = digits.iter().fold(0u32, |v, &d| v * 8 + u32::from(d - b'0'));
                i += 2;
                u8::try_from(v).ok()?
            }
            _ => return None,
        };
        out.push(byte);
        i += 2;
    }
    Some(out)
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let op = p.single_input()?;
    let data = stream::read_input(op)?;
    stream::out(&decode(&data).ok_or_else(|| diag::data_error(op))?);
    Ok(0)
}
