//! hex [-d] [FILE] (spec/small.md)

use crate::shared::codec;
use crate::shared::diag;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"d")?;
    let op = p.single_input()?;
    let data = stream::read_input(op)?;
    if p.has(b'd') {
        let digits: Vec<u8> = data.into_iter().filter(|&b| !matches!(b, b' ' | b'\t' | b'\n' | 0x0b | 0x0c | b'\r')).collect();
        let Some(decoded) = codec::hex_decode(&digits) else {
            return Err(diag::data_error(op));
        };
        stream::out(&decoded);
        return Ok(0);
    }
    for line in data.chunks(32) {
        stream::out(&codec::hex_encode(line));
        stream::out_byte(b'\n');
    }
    Ok(0)
}
