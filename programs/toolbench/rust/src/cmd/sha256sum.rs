//! sha256sum [-c] [FILE]... (spec/full.md 4)

use crate::shared::digest::{self, Sha256, SumIo};
use crate::shared::{diag, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

struct Io;

impl SumIo for Io {
    fn read(&mut self, name: &[u8]) -> Option<Vec<u8>> {
        stream::read_input(name).ok()
    }

    fn out(&mut self, bytes: &[u8]) {
        stream::out(bytes);
    }

    fn diag(&mut self, text: &[u8]) {
        diag::error(text);
    }
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"c")?;
    Ok(digest::sum_command::<Sha256>(p.has(b'c'), p.operands(0, usize::MAX)?, &mut Io))
}
