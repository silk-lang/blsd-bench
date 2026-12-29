//! csplit [-f PREFIX] [-n DIGITS] FILE PATTERN... (spec/standard.md)

use std::ffi::OsStr;
use std::fs;
use std::os::unix::ffi::OsStrExt;

use crate::shared::diag;
use crate::shared::lines;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

enum Pattern<'a> {
    Line(u64),
    Text(&'a [u8]),
}

/// Writes the pieces and removes them again if a pattern fails.
struct Writer<'a> {
    prefix: &'a [u8],
    digits: usize,
    created: Vec<Vec<u8>>,
}

impl Writer<'_> {
    fn emit(&mut self, piece: &[&[u8]]) -> Result<(), i32> {
        let number = self.created.len().to_string();
        let mut name = self.prefix.to_vec();
        name.resize(name.len() + self.digits.saturating_sub(number.len()), b'0');
        name.extend_from_slice(number.as_bytes());
        let data = piece.concat();
        fs::write(OsStr::from_bytes(&name), &data).map_err(|e| stream::fail(&name, &e))?;
        self.created.push(name);
        stream::out_u64(data.len() as u64);
        stream::out_byte(b'\n');
        Ok(())
    }

    fn fail(&self, pattern: &[u8], msg: &[u8]) -> i32 {
        for name in &self.created {
            let _ = fs::remove_file(OsStr::from_bytes(name));
        }
        diag::error(&[pattern, msg].concat());
        2
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"f:n:")?;
    let prefix = p.value(b'f').unwrap_or(b"xx");
    let digits = usize::try_from(p.number(b'n', 2, numconv::parse_positive)?).unwrap_or(usize::MAX);
    let ops = p.operands(2, usize::MAX)?;
    let mut patterns = Vec::new();
    for text in &ops[1..] {
        let pattern = match numconv::parse_positive(text) {
            Some(n) => Pattern::Line(n),
            None if text.len() >= 2 && text.starts_with(b"/") && text.ends_with(b"/") => Pattern::Text(&text[1..text.len() - 1]),
            None => return Err(opts::invalid_argument(text)),
        };
        patterns.push((pattern, text));
    }
    let data = stream::read_input(&ops[0])?;
    let lines: Vec<&[u8]> = lines::split(&data).collect();
    let mut w = Writer { prefix, digits, created: Vec::new() };
    let mut at = 0;
    for (idx, (pattern, text)) in patterns.into_iter().enumerate() {
        let end = match pattern {
            Pattern::Line(n) => {
                let t = usize::try_from(n - 1).unwrap_or(usize::MAX);
                if t < at || t > lines.len() || (t == at && idx > 0) {
                    return Err(w.fail(text, b": line number out of range"));
                }
                t
            }
            Pattern::Text(needle) => {
                let from = if idx == 0 { at } else { at + 1 };
                let found = lines.get(from..).and_then(|rest| rest.iter().position(|l| contains(lines::content(l), needle)));
                match found {
                    Some(k) => from + k,
                    None => return Err(w.fail(text, b": match not found")),
                }
            }
        };
        w.emit(&lines[at..end])?;
        at = end;
    }
    w.emit(&lines[at..])?;
    Ok(0)
}

fn contains(hay: &[u8], needle: &[u8]) -> bool {
    needle.is_empty() || hay.windows(needle.len()).any(|w| w == needle)
}
