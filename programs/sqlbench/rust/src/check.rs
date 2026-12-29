//! Whole-file validation for `check` (spec/format.md section 9). Pages are
//! read directly, outside the cache.

use crate::format::*;
use crate::pager::{format_err, Pager};
use crate::Result;

struct Checker<'a> {
    pager: &'a Pager,
    /// Table id + 1 of the tree owning each page, 0 if none yet.
    owner: Vec<u8>,
    /// (page, next pointer) of each leaf, left to right.
    leaves: Vec<(u64, u64)>,
    rows: u64,
    buf: Vec<u8>,
}

impl Checker<'_> {
    /// Visits page `p` at `level` (1 = root) of table `t`'s tree. Every key
    /// must lie in `[lo, hi)` (`None` = unbounded).
    fn walk(
        &mut self,
        t: usize,
        p: u64,
        level: u32,
        lo: Option<i64>,
        hi: Option<i64>,
    ) -> Result<()> {
        let depth = self.pager.header.tables[t].depth;
        if p < 1 || p >= self.pager.header.page_count {
            return Err(format_err("page pointer out of range"));
        }
        if self.owner[p as usize] != 0 {
            return Err(format_err("page reached twice"));
        }
        self.owner[p as usize] = t as u8 + 1;
        self.pager.read_raw(p, &mut self.buf)?;
        let b = &self.buf;
        validate_page(b, self.pager.header.page_count).map_err(format_err)?;
        let want = if level == depth { LEAF } else { INTERNAL };
        if page_kind(b) != want || page_table(b) as usize != t {
            return Err(format_err("unexpected page kind or table"));
        }
        let n = page_count_field(b);
        let in_bounds = |k: i64| lo.is_none_or(|l| k >= l) && hi.is_none_or(|h| k < h);
        if want == LEAF {
            let rb = TABLES[t].row_bytes;
            if !in_bounds(leaf_key(b, rb, 0)) || !in_bounds(leaf_key(b, rb, n - 1)) {
                return Err(format_err("key outside parent bounds"));
            }
            self.leaves.push((p, leaf_next(b)));
            self.rows += n as u64;
            return Ok(());
        }
        if !in_bounds(internal_key(b, 0)) || !in_bounds(internal_key(b, n - 1)) {
            return Err(format_err("key outside parent bounds"));
        }
        let keys: Vec<i64> = (0..n).map(|i| internal_key(b, i)).collect();
        let children: Vec<u64> = (0..=n).map(|i| internal_child(b, i)).collect();
        for (i, &c) in children.iter().enumerate() {
            let clo = if i == 0 { lo } else { Some(keys[i - 1]) };
            let chi = if i == n { hi } else { Some(keys[i]) };
            self.walk(t, c, level + 1, clo, chi)?;
        }
        Ok(())
    }
}

/// Validates the whole file; returns (customers rows, orders rows, pages).
pub fn check(pager: &Pager) -> Result<(u64, u64, u64)> {
    let pc = pager.header.page_count;
    let mut c = Checker {
        pager,
        owner: vec![0; pc as usize],
        leaves: Vec::new(),
        rows: 0,
        buf: vec![0; PAGE_SIZE],
    };
    for t in 0..TABLES.len() {
        let d = pager.header.tables[t];
        if d.root == 0 {
            continue;
        }
        c.leaves.clear();
        c.rows = 0;
        c.walk(t, d.root, 1, None, None)?;
        if c.rows != d.rows {
            return Err(format_err("row count mismatch"));
        }
        if c.leaves[0].0 != d.first {
            return Err(format_err("first leaf is not the leftmost leaf"));
        }
        for w in c.leaves.windows(2) {
            if w[0].1 != w[1].0 {
                return Err(format_err("leaf chain does not match tree"));
            }
        }
        if c.leaves[c.leaves.len() - 1].1 != 0 {
            return Err(format_err("leaf chain does not end at the last leaf"));
        }
    }
    if c.owner[1..].contains(&0) {
        return Err(format_err("page not in any tree"));
    }
    let h = &pager.header;
    Ok((h.tables[CUSTOMERS].rows, h.tables[ORDERS].rows, pc))
}
