//! tsort [FILE] (spec/full.md): topological order, first appearance first.

use std::collections::{BTreeSet, HashMap};

use crate::shared::diag;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let op = p.single_input()?;
    let data = stream::read_input(op)?;
    let tokens: Vec<&[u8]> = data.split(|b| b.is_ascii_whitespace() || *b == 0x0b).filter(|t| !t.is_empty()).collect();
    if !tokens.len().is_multiple_of(2) {
        return Err(diag::data_error(op));
    }
    let mut index: HashMap<&[u8], usize> = HashMap::new();
    let mut names: Vec<&[u8]> = Vec::new();
    let mut ids = Vec::with_capacity(tokens.len());
    for &t in &tokens {
        let next = names.len();
        let id = *index.entry(t).or_insert(next);
        if id == next {
            names.push(t);
        }
        ids.push(id);
    }
    let pairs: Vec<(usize, usize)> = ids.chunks(2).map(|pair| (pair[0], pair[1])).collect();
    let n = names.len();
    let (mut succ, mut preds) = (vec![Vec::new(); n], vec![0usize; n]);
    for (a, b) in pairs {
        if a != b {
            succ[a].push(b);
            preds[b] += 1;
        }
    }
    let mut ready: BTreeSet<usize> = (0..n).filter(|&i| preds[i] == 0).collect();
    let mut unprinted: BTreeSet<usize> = (0..n).collect();
    let mut status = 0;
    while let Some(&first) = unprinted.first() {
        let node = match ready.pop_first() {
            Some(node) => node,
            None => {
                diag::error(&[op, b": input contains a loop"].concat());
                status = 1;
                first
            }
        };
        unprinted.remove(&node);
        stream::out(names[node]);
        stream::out_byte(b'\n');
        for &s in &succ[node] {
            preds[s] -= 1;
            if preds[s] == 0 && unprinted.contains(&s) {
                ready.insert(s);
            }
        }
    }
    Ok(status)
}
