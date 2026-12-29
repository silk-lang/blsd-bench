//! realpath PATH... (spec/standard.md)

use crate::shared::fsx;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let mut status = 0;
    for op in p.operands(1, usize::MAX)? {
        match fsx::real_path(op) {
            Ok(path) => {
                stream::out(&path);
                stream::out_byte(b'\n');
            }
            Err(e) => status = stream::fail(op, &e),
        }
    }
    Ok(status)
}
