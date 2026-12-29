//! echo [-n]... [ARG]... (spec/standard.md): no escapes, no other options.

use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    let args = &args[1..];
    let n = args.iter().take_while(|a| a.as_slice() == b"-n").count();
    stream::out(&args[n..].join(&b' '));
    if n == 0 {
        stream::out_byte(b'\n');
    }
    0
}
