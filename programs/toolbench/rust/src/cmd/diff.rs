//! diff [-u] FILE1 FILE2 (spec/standard.md): line differences from the
//! LCS traceback the spec defines, in normal or unified format.

use std::ops::Range;

use crate::shared::diag;
use crate::shared::lines;
use crate::shared::opts;
use crate::shared::stream;

const MAX_CELLS: usize = 25_000_000;

#[derive(Clone, Copy, PartialEq, Eq)]
enum Edit {
    Keep,
    Delete,
    Insert,
}

/// One step of the edit script with the FILE1 and FILE2 line indices at it.
#[derive(Clone, Copy)]
struct Step {
    edit: Edit,
    i: usize,
    j: usize,
}

/// The edit script, or None when the middle part is too large.
fn script(a: &[&[u8]], b: &[&[u8]]) -> Option<Vec<Step>> {
    let (n, m) = (a.len(), b.len());
    let p = a.iter().zip(b).take_while(|(x, y)| x == y).count();
    let s = a[p..].iter().rev().zip(b[p..].iter().rev()).take_while(|(x, y)| x == y).count();
    let (xa, xb) = (&a[p..n - s], &b[p..m - s]);
    let (na, nb) = (xa.len(), xb.len());
    if na.checked_mul(nb).is_none_or(|c| c > MAX_CELLS) {
        return None;
    }
    // l[i * w + j]: length of the LCS of xa[i..] and xb[j..].
    let w = nb + 1;
    let mut l = vec![0u32; (na + 1) * w];
    for i in (0..na).rev() {
        for j in (0..nb).rev() {
            l[i * w + j] = if xa[i] == xb[j] { l[(i + 1) * w + j + 1] + 1 } else { l[(i + 1) * w + j].max(l[i * w + j + 1]) };
        }
    }
    let mut steps: Vec<Step> = (0..p).map(|k| Step { edit: Edit::Keep, i: k, j: k }).collect();
    let (mut i, mut j) = (0, 0);
    while i < na && j < nb {
        let edit = if xa[i] == xb[j] {
            Edit::Keep
        } else if l[(i + 1) * w + j] >= l[i * w + j + 1] {
            Edit::Delete
        } else {
            Edit::Insert
        };
        steps.push(Step { edit, i: p + i, j: p + j });
        i += usize::from(edit != Edit::Insert);
        j += usize::from(edit != Edit::Delete);
    }
    steps.extend((i..na).map(|i| Step { edit: Edit::Delete, i: p + i, j: p + nb }));
    steps.extend((j..nb).map(|j| Step { edit: Edit::Insert, i: p + na, j: p + j }));
    steps.extend((0..s).map(|k| Step { edit: Edit::Keep, i: n - s + k, j: m - s + k }));
    Some(steps)
}

/// Step index ranges of the maximal runs of deletions and insertions.
fn blocks(steps: &[Step]) -> Vec<Range<usize>> {
    let mut out = Vec::new();
    let mut k = 0;
    while k < steps.len() {
        if steps[k].edit == Edit::Keep {
            k += 1;
            continue;
        }
        let k0 = k;
        while k < steps.len() && steps[k].edit != Edit::Keep {
            k += 1;
        }
        out.push(k0..k);
    }
    out
}

fn put_line(mark: &[u8], line: &[u8]) {
    stream::out(mark);
    stream::out(line);
    if !line.ends_with(b"\n") {
        stream::out(b"\n\\ No newline at end of file\n");
    }
}

/// `first` or `first,last` (1-based).
fn put_range(first: usize, last: usize) {
    stream::out_u64(first as u64);
    if first != last {
        stream::out_byte(b',');
        stream::out_u64(last as u64);
    }
}

fn normal(steps: &[Step], blocks: &[Range<usize>], a: &[&[u8]], b: &[&[u8]]) {
    for blk in blocks {
        let block = &steps[blk.clone()];
        let dels: Vec<usize> = block.iter().filter(|s| s.edit == Edit::Delete).map(|s| s.i).collect();
        let ins: Vec<usize> = block.iter().filter(|s| s.edit == Edit::Insert).map(|s| s.j).collect();
        match (dels.first(), dels.last(), ins.first(), ins.last()) {
            (Some(&d0), Some(&d1), Some(&i0), Some(&i1)) => {
                put_range(d0 + 1, d1 + 1);
                stream::out_byte(b'c');
                put_range(i0 + 1, i1 + 1);
            }
            (Some(&d0), Some(&d1), _, _) => {
                put_range(d0 + 1, d1 + 1);
                stream::out_byte(b'd');
                stream::out_u64(block[0].j as u64);
            }
            (_, _, Some(&i0), Some(&i1)) => {
                stream::out_u64(block[0].i as u64);
                stream::out_byte(b'a');
                put_range(i0 + 1, i1 + 1);
            }
            _ => {}
        }
        stream::out_byte(b'\n');
        dels.iter().for_each(|&x| put_line(b"< ", a[x]));
        if !dels.is_empty() && !ins.is_empty() {
            stream::out(b"---\n");
        }
        ins.iter().for_each(|&y| put_line(b"> ", b[y]));
    }
}

fn put_hunk_range(start: usize, count: usize) {
    stream::out_u64((start + usize::from(count > 0)) as u64);
    if count != 1 {
        stream::out_byte(b',');
        stream::out_u64(count as u64);
    }
}

fn unified(steps: &[Step], blocks: &[Range<usize>], a: &[&[u8]], b: &[&[u8]]) {
    // Blocks at most 6 kept lines apart share a hunk.
    let mut hunks: Vec<Range<usize>> = Vec::new();
    for blk in blocks {
        match hunks.last_mut() {
            Some(h) if blk.start - h.end <= 6 => h.end = blk.end,
            _ => hunks.push(blk.clone()),
        }
    }
    for h in hunks {
        let (h0, h1) = (h.start.saturating_sub(3), (h.end + 3).min(steps.len()));
        let hunk = &steps[h0..h1];
        let c1 = hunk.iter().filter(|s| s.edit != Edit::Insert).count();
        let c2 = hunk.iter().filter(|s| s.edit != Edit::Delete).count();
        stream::out(b"@@ -");
        put_hunk_range(hunk[0].i, c1);
        stream::out(b" +");
        put_hunk_range(hunk[0].j, c2);
        stream::out(b" @@\n");
        let mut k = 0;
        while k < hunk.len() {
            if hunk[k].edit == Edit::Keep {
                put_line(b" ", a[hunk[k].i]);
                k += 1;
                continue;
            }
            let run = &hunk[k..k + hunk[k..].iter().take_while(|s| s.edit != Edit::Keep).count()];
            run.iter().filter(|s| s.edit == Edit::Delete).for_each(|s| put_line(b"-", a[s.i]));
            run.iter().filter(|s| s.edit == Edit::Insert).for_each(|s| put_line(b"+", b[s.j]));
            k += run.len();
        }
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"u")?;
    let ops = p.operands(2, 2)?;
    let da = stream::read_input(&ops[0])?;
    let db = stream::read_input(&ops[1])?;
    let a: Vec<&[u8]> = lines::split(&da).collect();
    let b: Vec<&[u8]> = lines::split(&db).collect();
    let Some(steps) = script(&a, &b) else {
        diag::error(b"input too large");
        return Ok(2);
    };
    let blocks = blocks(&steps);
    if blocks.is_empty() {
        return Ok(0);
    }
    if p.has(b'u') {
        for (mark, op) in [(b"--- ", &ops[0]), (b"+++ ", &ops[1])] {
            stream::out(mark);
            stream::out(op);
            stream::out_byte(b'\n');
        }
        unified(&steps, &blocks, &a, &b);
    } else {
        normal(&steps, &blocks, &a, &b);
    }
    Ok(1)
}
