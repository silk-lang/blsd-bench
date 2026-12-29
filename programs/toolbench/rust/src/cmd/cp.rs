//! cp [-r] [-p] SRC... DEST (spec/full.md 2)

use crate::shared::{fsx, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"rp")?;
    let mut failed = false;
    for (src, dst) in fsx::dest_pairs(p.operands(0, usize::MAX)?)? {
        fsx::copy_entry(&src, &dst, p.has(b'r'), p.has(b'p'), &mut failed);
    }
    Ok(if failed { 2 } else { 0 })
}
