//! base64 [-d] [-w COLS] [FILE] (spec/small.md)

use crate::shared::codec;
use crate::shared::diag;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"dw:")?;
    let cols = usize::try_from(p.number(b'w', 76, numconv::parse_count)?).unwrap_or(usize::MAX);
    let op = p.single_input()?;
    let data = stream::read_input(op)?;
    if p.has(b'd') {
        let text: Vec<u8> = data.into_iter().filter(|&b| b != b'\n' && b != b'\r').collect();
        let Some(decoded) = codec::base64_decode(&text) else {
            return Err(diag::data_error(op));
        };
        stream::out(&decoded);
        return Ok(0);
    }
    let text = codec::base64_encode(&data);
    if text.is_empty() {
        return Ok(0);
    }
    for line in text.chunks(if cols == 0 { text.len() } else { cols }) {
        stream::out(line);
        stream::out_byte(b'\n');
    }
    Ok(0)
}
