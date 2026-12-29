//! test EXPRESSION (spec/standard.md): POSIX evaluation by argument count.
//! Option parsing does not apply.

use crate::shared::diag;
use crate::shared::fsx::{self, Kind};
use crate::shared::numconv;
use crate::shared::opts;

const UNARY: [&[u8]; 9] = [b"-e", b"-f", b"-d", b"-h", b"-L", b"-p", b"-s", b"-n", b"-z"];
const BINARY: [&[u8]; 8] = [b"=", b"!=", b"-eq", b"-ne", b"-lt", b"-le", b"-gt", b"-ge"];

fn unary(op: &[u8], x: &[u8]) -> bool {
    match op {
        b"-n" => !x.is_empty(),
        b"-z" => x.is_empty(),
        b"-h" | b"-L" => fsx::lstat(x).is_ok_and(|m| fsx::kind(&m) == Kind::Symlink),
        _ => fsx::stat(x).is_ok_and(|m| match op {
            b"-f" => fsx::kind(&m) == Kind::Regular,
            b"-d" => fsx::kind(&m) == Kind::Directory,
            b"-p" => fsx::kind(&m) == Kind::Fifo,
            b"-s" => std::os::unix::fs::MetadataExt::size(&m) > 0,
            _ => true,
        }),
    }
}

fn int(s: &[u8]) -> Result<i64, i32> {
    numconv::parse_int(s).ok_or_else(|| opts::invalid_number(s))
}

fn binary(x: &[u8], op: &[u8], y: &[u8]) -> Result<bool, i32> {
    Ok(match op {
        b"=" => x == y,
        b"!=" => x != y,
        _ => {
            let (a, b) = (int(x)?, int(y)?);
            match op {
                b"-eq" => a == b,
                b"-ne" => a != b,
                b"-lt" => a < b,
                b"-le" => a <= b,
                b"-gt" => a > b,
                _ => a >= b,
            }
        }
    })
}

fn eval(a: &[&[u8]]) -> Result<bool, i32> {
    let invalid = |x: &[u8]| Err(opts::invalid_argument(x));
    match *a {
        [] => Ok(false),
        [x] => Ok(!x.is_empty()),
        [b"!", _] => Ok(!eval(&a[1..])?),
        [op, x] if UNARY.contains(&op) => Ok(unary(op, x)),
        [x, _] => invalid(x),
        [x, op, y] if BINARY.contains(&op) => binary(x, op, y),
        [b"!", _, _] => Ok(!eval(&a[1..])?),
        [b"(", _, b")"] => eval(&a[1..2]),
        [_, x, _] => invalid(x),
        [b"!", _, _, _] => Ok(!eval(&a[1..])?),
        [b"(", _, _, b")"] => eval(&a[1..3]),
        [x, _, _, _] => invalid(x),
        _ => Err(diag::usage("extra operand: ", a[4])),
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    let a: Vec<&[u8]> = args[1..].iter().map(|x| &x[..]).collect();
    match eval(&a) {
        Ok(true) => 0,
        Ok(false) => 1,
        Err(status) => status,
    }
}
