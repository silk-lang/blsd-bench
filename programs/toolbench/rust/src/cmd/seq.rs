//! seq [-w] [-s SEP] [FIRST [INCR]] LAST (spec/standard.md). An argument
//! of `-` and a digit is an operand, so options are parsed here.

use crate::shared::diag;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let (mut sep, mut wide): (&[u8], bool) = (b"\n", false);
    let mut i = 1;
    while let Some(a) = args.get(i) {
        if a == b"--" {
            i += 1;
            break;
        }
        if a.len() < 2 || a[0] != b'-' || a[1].is_ascii_digit() {
            break;
        }
        for (j, &c) in a.iter().enumerate().skip(1) {
            match c {
                b'w' => wide = true,
                b's' => {
                    sep = if j + 1 < a.len() {
                        &a[j + 1..]
                    } else {
                        i += 1;
                        args.get(i).ok_or_else(|| diag::usage("missing argument: -s", b""))?
                    };
                    break;
                }
                _ => return Err(diag::usage("invalid option: ", &[b'-', c])),
            }
        }
        i += 1;
    }
    let ops = &args[i.min(args.len())..];
    if ops.is_empty() {
        return Err(diag::usage("missing operand", b""));
    }
    if ops.len() > 3 {
        return Err(diag::usage("extra operand: ", &ops[3]));
    }
    let vals = ops.iter().map(|x| numconv::parse_int(x).ok_or_else(|| opts::invalid_number(x))).collect::<Result<Vec<_>, _>>()?;
    let last = vals[vals.len() - 1];
    let first = if vals.len() >= 2 { vals[0] } else { 1 };
    let incr = if vals.len() == 3 { vals[1] } else { 1 };
    if incr == 0 {
        return Err(opts::invalid_argument(&ops[1]));
    }
    let width = first.to_string().len().max(last.to_string().len());
    let mut v = first;
    let mut started = false;
    while (incr > 0 && v <= last) || (incr < 0 && v >= last) {
        if started {
            stream::out(sep);
        }
        started = true;
        let text = if wide {
            let digits = v.unsigned_abs().to_string();
            let sign = if v < 0 { "-" } else { "" };
            format!("{sign}{digits:0>w$}", w = width - sign.len())
        } else {
            v.to_string()
        };
        stream::out(text.as_bytes());
        v += incr;
    }
    if started {
        stream::out_byte(b'\n');
    }
    Ok(0)
}
