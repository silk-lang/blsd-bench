//! POSIX-style option parsing (spec/m1.md 1.5).
//!
//! Every `Err(status)` in this module means a usage diagnostic has already
//! been printed and the command exits with `status` (2).

use crate::shared::diag;

/// The options and operands of one command line.
pub struct Parsed<'a> {
    found: Vec<(u8, Option<&'a [u8]>)>,
    operands: &'a [Vec<u8>],
}

/// Scans args (args[0] is the command name). spec lists option letters; a
/// letter followed by ':' takes an argument.
pub fn parse<'a>(args: &'a [Vec<u8>], spec: &[u8]) -> Result<Parsed<'a>, i32> {
    let mut found = Vec::new();
    let mut i = 1;
    while let Some(a) = args.get(i) {
        if a == b"--" {
            i += 1;
            break;
        }
        if a.len() < 2 || a[0] != b'-' {
            break;
        }
        let mut j = 1;
        while j < a.len() {
            let c = a[j];
            let letter = [b'-', c];
            let Some(at) = spec.iter().position(|&s| s == c && c != b':') else {
                return Err(diag::usage("invalid option: ", &letter));
            };
            if spec.get(at + 1) != Some(&b':') {
                found.push((c, None));
                j += 1;
                continue;
            }
            let value = if j + 1 < a.len() {
                &a[j + 1..]
            } else {
                i += 1;
                match args.get(i) {
                    Some(v) => &v[..],
                    None => return Err(diag::usage("missing argument: ", &letter)),
                }
            };
            found.push((c, Some(value)));
            break;
        }
        i += 1;
    }
    Ok(Parsed { found, operands: &args[i.min(args.len())..] })
}

impl<'a> Parsed<'a> {
    /// Whether option c was given.
    pub fn has(&self, c: u8) -> bool {
        self.found.iter().any(|&(x, _)| x == c)
    }

    /// The argument of the last occurrence of option c.
    pub fn value(&self, c: u8) -> Option<&'a [u8]> {
        self.found.iter().rev().find(|&&(x, _)| x == c).and_then(|&(_, v)| v)
    }

    /// Every option argument with its letter, in command-line order.
    pub fn values(&self) -> impl Iterator<Item = (u8, &'a [u8])> + '_ {
        self.found.iter().filter_map(|&(c, v)| Some((c, v?)))
    }

    /// The value of option c converted by conv, or `default` without it;
    /// a value conv rejects is `invalid number: X`.
    pub fn number<T>(&self, c: u8, default: T, conv: impl Fn(&[u8]) -> Option<T>) -> Result<T, i32> {
        match self.value(c) {
            None => Ok(default),
            Some(v) => conv(v).ok_or_else(|| invalid_number(v)),
        }
    }

    /// The operands, if there are between min and max of them.
    pub fn operands(&self, min: usize, max: usize) -> Result<&'a [Vec<u8>], i32> {
        let ops = self.operands;
        if ops.len() < min {
            Err(diag::usage("missing operand", b""))
        } else if ops.len() > max {
            Err(diag::usage("extra operand: ", &ops[max]))
        } else {
            Ok(ops)
        }
    }

    /// The one optional input operand, `-` (standard input) when absent.
    pub fn single_input(&self) -> Result<&'a [u8], i32> {
        Ok(self.operands(0, 1)?.first().map_or(b"-", |a| a))
    }
}

/// "invalid argument: X"
pub fn invalid_argument(arg: &[u8]) -> i32 {
    diag::usage("invalid argument: ", arg)
}

/// "invalid number: X"
pub fn invalid_number(arg: &[u8]) -> i32 {
    diag::usage("invalid number: ", arg)
}
