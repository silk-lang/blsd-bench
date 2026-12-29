//! join [-t SEP] [-1 FIELD] [-2 FIELD] [-a N] [-v N] FILE1 FILE2
//! (spec/standard.md): relational join on a field.

use crate::shared::lines;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

/// A line split into its join key and its other fields.
struct Row<'a> {
    key: &'a [u8],
    rest: Vec<&'a [u8]>,
}

fn rows(data: &[u8], field: usize, sep: Option<u8>) -> Vec<Row<'_>> {
    lines::split(data)
        .map(|line| {
            let content = lines::content(line);
            let mut fields: Vec<&[u8]> = match sep {
                Some(s) => content.split(|&b| b == s).collect(),
                None => content.split(|&b| b == b' ' || b == b'\t').filter(|f| !f.is_empty()).collect(),
            };
            let key = if fields.len() >= field { fields.remove(field - 1) } else { b"" };
            Row { key, rest: fields }
        })
        .collect()
}

/// The end of the group of rows sharing rows[i]'s key.
fn group_end(rows: &[Row], i: usize) -> usize {
    i + rows[i..].iter().take_while(|r| r.key == rows[i].key).count()
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"t:1:2:a:v:")?;
    let mut sep = None;
    let mut fields = [1usize, 1];
    let (mut unpaired, mut only) = ([false; 2], [false; 2]);
    // Validated in command-line order.
    for (c, v) in p.values() {
        match c {
            b't' => match v {
                &[b] => sep = Some(b),
                _ => return Err(opts::invalid_argument(v)),
            },
            b'1' | b'2' => {
                let n = numconv::parse_positive(v).ok_or_else(|| opts::invalid_number(v))?;
                fields[usize::from(c - b'1')] = usize::try_from(n).unwrap_or(usize::MAX);
            }
            _ => {
                let file = match v {
                    b"1" => 0,
                    b"2" => 1,
                    _ => return Err(opts::invalid_argument(v)),
                };
                if c == b'a' {
                    unpaired[file] = true;
                } else {
                    only[file] = true;
                }
            }
        }
    }
    let ops = p.operands(2, 2)?;
    let da = stream::read_input(&ops[0])?;
    let db = stream::read_input(&ops[1])?;
    let products = only == [false; 2];
    let unpaired = [unpaired[0] || only[0], unpaired[1] || only[1]];
    let osep = sep.unwrap_or(b' ');
    let put = |key: &[u8], rest: &mut dyn Iterator<Item = &&[u8]>| {
        stream::out(key);
        for f in rest {
            stream::out_byte(osep);
            stream::out(f);
        }
        stream::out_byte(b'\n');
    };
    let put_rows = |rows: &[Row]| rows.iter().for_each(|r| put(r.key, &mut r.rest.iter()));
    let (a, b) = (rows(&da, fields[0], sep), rows(&db, fields[1], sep));
    let (mut i, mut j) = (0, 0);
    while i < a.len() && j < b.len() {
        let (ka, kb) = (a[i].key, b[j].key);
        if ka < kb {
            let e = group_end(&a, i);
            if unpaired[0] {
                put_rows(&a[i..e]);
            }
            i = e;
        } else if ka > kb {
            let e = group_end(&b, j);
            if unpaired[1] {
                put_rows(&b[j..e]);
            }
            j = e;
        } else {
            let (ea, eb) = (group_end(&a, i), group_end(&b, j));
            if products {
                for ra in &a[i..ea] {
                    for rb in &b[j..eb] {
                        put(ka, &mut ra.rest.iter().chain(&rb.rest));
                    }
                }
            }
            (i, j) = (ea, eb);
        }
    }
    if unpaired[0] {
        put_rows(&a[i..]);
    }
    if unpaired[1] {
        put_rows(&b[j..]);
    }
    Ok(0)
}
