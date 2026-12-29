//! yes [STRING]... (spec/standard.md): repeat a line until killed by
//! SIGPIPE (or a write error). Option parsing does not apply.

use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    let mut line = if args.len() > 1 { args[1..].join(&b' ') } else { b"y".to_vec() };
    line.push(b'\n');
    let chunk = line.repeat((8192 / line.len()).max(1));
    loop {
        stream::out(&chunk);
    }
}
