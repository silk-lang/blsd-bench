//! B+ tree over the pager (spec/format.md sections 5 and 6).

use crate::format::*;
use crate::pager::{format_err, Pager};
use crate::Result;

/// Index of the first key in `keys(0..n)` that is `> x` (upper bound).
#[inline]
fn internal_upper_bound(p: &[u8], n: usize, x: i64) -> usize {
    let (mut lo, mut hi) = (0, n);
    while lo < hi {
        let mid = (lo + hi) / 2;
        if internal_key(p, mid) <= x {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    lo
}

/// Index of the first row with key `>= x` (lower bound).
#[inline]
fn leaf_lower_bound(p: &[u8], rb: usize, n: usize, x: i64) -> usize {
    let (mut lo, mut hi) = (0, n);
    while lo < hi {
        let mid = (lo + hi) / 2;
        if leaf_key(p, rb, mid) < x {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    lo
}

/// Decodes row `i` of a leaf into the first `cols` entries of `out`.
#[inline]
pub fn read_row(p: &[u8], cols: usize, i: usize, out: &mut [i64]) {
    let base = LEAF_ROWS + i * cols * 8;
    for (c, v) in out[..cols].iter_mut().enumerate() {
        *v = get_i64(p, base + 8 * c);
    }
}

/// One internal page on an insert's descent path.
struct PathEntry {
    page: u64,
    frame: usize,
    child: usize,
}

/// The B+ tree operations of one database.
pub struct Db {
    pub pager: Pager,
    path: Vec<PathEntry>,
}

impl Db {
    pub fn new(pager: Pager) -> Db {
        Db { pager, path: Vec::with_capacity(MAX_DEPTH as usize) }
    }

    /// Descends from the root to the leaf for `x`, remembering internal
    /// pages in `self.path` when `record` is set. Returns (leaf page, frame).
    fn descend(&mut self, t: usize, x: i64, record: bool) -> Result<(u64, usize)> {
        let d = self.pager.header.tables[t];
        let mut p = d.root;
        self.path.clear();
        for _ in 1..d.depth {
            let fi = self.pager.fetch(p, t, INTERNAL)?;
            let b = self.pager.page(fi);
            let i = internal_upper_bound(b, page_count_field(b), x);
            let child = internal_child(b, i);
            if record {
                self.path.push(PathEntry { page: p, frame: fi, child: i });
            }
            p = child;
        }
        let fi = self.pager.fetch(p, t, LEAF)?;
        Ok((p, fi))
    }

    /// Tree lookup; returns the leaf frame and row index if `x` is present.
    /// Does not count toward rows_visited.
    pub fn lookup(&mut self, t: usize, x: i64) -> Result<Option<(usize, usize)>> {
        if self.pager.header.tables[t].root == 0 {
            return Ok(None);
        }
        let (_, fi) = self.descend(t, x, false)?;
        let b = self.pager.page(fi);
        let rb = TABLES[t].row_bytes;
        let n = page_count_field(b);
        let i = leaf_lower_bound(b, rb, n, x);
        Ok((i < n && leaf_key(b, rb, i) == x).then_some((fi, i)))
    }

    /// `get`: lookup that counts a found row as visited.
    pub fn get(&mut self, t: usize, x: i64, row: &mut [i64]) -> Result<bool> {
        match self.lookup(t, x)? {
            Some((fi, i)) => {
                self.pager.stats.rows_visited += 1;
                read_row(self.pager.page(fi), TABLES[t].cols, i, row);
                Ok(true)
            }
            None => Ok(false),
        }
    }

    /// Overwrites the existing row with key `row[0]` (spec/m3.md 6.4):
    /// descend as a lookup, overwrite the row in the leaf, mark it dirty.
    pub fn update_in_place(&mut self, t: usize, row: &[i64]) -> Result<()> {
        let rb = TABLES[t].row_bytes;
        let (_, fi) = self.descend(t, row[0], false)?;
        let b = self.pager.page(fi);
        let n = page_count_field(b);
        let i = leaf_lower_bound(b, rb, n, row[0]);
        if i >= n || leaf_key(b, rb, i) != row[0] {
            return Err(format_err("updated key not found"));
        }
        write_row(self.pager.page_mut(fi), LEAF_ROWS + i * rb, row);
        Ok(())
    }

    /// Inserts `row` (the table's columns) into table `t`. Returns false,
    /// leaving the tree unchanged, if the key is already present.
    pub fn insert(&mut self, t: usize, row: &[i64]) -> Result<bool> {
        let def = &TABLES[t];
        let (rb, lc) = (def.row_bytes, def.lc);
        let x = row[0];
        if self.pager.header.tables[t].root == 0 {
            let (p, fi) = self.pager.allocate()?;
            let b = self.pager.page_mut(fi);
            init_page(b, LEAF, t, 1);
            write_row(b, LEAF_ROWS, row);
            let d = &mut self.pager.header.tables[t];
            *d = crate::pager::TableDesc { root: p, rows: 1, depth: 1, first: p };
            return Ok(true);
        }
        let (lp, lfi) = self.descend(t, x, true)?;
        let b = self.pager.page(lfi);
        let n = page_count_field(b);
        let i = leaf_lower_bound(b, rb, n, x);
        if i < n && leaf_key(b, rb, i) == x {
            return Ok(false);
        }
        if n < lc {
            let b = self.pager.page_mut(lfi);
            let at = LEAF_ROWS + i * rb;
            b.copy_within(at..LEAF_ROWS + n * rb, at + rb);
            write_row(b, at, row);
            put_u32(b, 8, (n + 1) as u32);
            self.pager.header.tables[t].rows += 1;
            return Ok(true);
        }

        // Leaf split (step 4): the LC + 1 rows in order, left keeps `half`.
        let mut tmp = [0u8; PAGE_SIZE];
        {
            let src = &b[LEAF_ROWS..LEAF_ROWS + n * rb];
            tmp[..i * rb].copy_from_slice(&src[..i * rb]);
            write_row(&mut tmp, i * rb, row);
            tmp[(i + 1) * rb..(n + 1) * rb].copy_from_slice(&src[i * rb..]);
        }
        let old_next = leaf_next(b);
        let half = lc.div_ceil(2); // floor((LC + 1) / 2)
        let total = n + 1;
        let (rp, rfi) = self.pager.allocate()?;
        {
            let r = self.pager.page_mut(rfi);
            init_page(r, LEAF, t, total - half);
            put_u64(r, LEAF_NEXT, old_next);
            r[LEAF_ROWS..LEAF_ROWS + (total - half) * rb]
                .copy_from_slice(&tmp[half * rb..total * rb]);
        }
        {
            let l = self.pager.page_mut(lfi);
            l[LEAF_ROWS..LEAF_ROWS + half * rb].copy_from_slice(&tmp[..half * rb]);
            l[LEAF_ROWS + half * rb..LEAF_ROWS + n * rb].fill(0);
            put_u32(l, 8, half as u32);
            put_u64(l, LEAF_NEXT, rp);
        }
        self.pager.stats.leaf_splits += 1;
        let mut sep = get_i64(&tmp, half * rb);
        let mut child = rp;
        let mut left = lp;

        // Insert (sep, child) into the parents (steps 5 to 7).
        loop {
            let Some(e) = self.path.pop() else {
                let (np, nfi) = self.pager.allocate()?;
                let r = self.pager.page_mut(nfi);
                init_page(r, INTERNAL, t, 1);
                put_u64(r, INTERNAL_CHILD0, left);
                put_i64(r, INTERNAL_PAIRS, sep);
                put_u64(r, INTERNAL_PAIRS + 8, child);
                let d = &mut self.pager.header.tables[t];
                d.root = np;
                d.depth += 1;
                self.pager.stats.root_splits += 1;
                break;
            };
            // Pair `i` is (key i, child i + 1), so the new key at position
            // e.child with its child right after it is a new pair e.child.
            let ci = e.child;
            let k = page_count_field(self.pager.page(e.frame));
            if k < IC {
                let b = self.pager.page_mut(e.frame);
                let at = INTERNAL_PAIRS + 16 * ci;
                b.copy_within(at..INTERNAL_PAIRS + 16 * k, at + 16);
                put_i64(b, at, sep);
                put_u64(b, at + 8, child);
                put_u32(b, 8, (k + 1) as u32);
                break;
            }
            // Internal split (step 6): IC + 1 pairs after child 0.
            let mut pairs = [0u8; 16 * (IC + 1)];
            {
                let src = &self.pager.page(e.frame)[INTERNAL_PAIRS..INTERNAL_PAIRS + 16 * k];
                pairs[..16 * ci].copy_from_slice(&src[..16 * ci]);
                put_i64(&mut pairs, 16 * ci, sep);
                put_u64(&mut pairs, 16 * ci + 8, child);
                pairs[16 * (ci + 1)..].copy_from_slice(&src[16 * ci..]);
            }
            let m = IC.div_ceil(2); // floor((IC + 1) / 2) = 127
            let up = get_i64(&pairs, 16 * m);
            let right_child0 = get_u64(&pairs, 16 * m + 8);
            let (rp, rfi) = self.pager.allocate()?;
            {
                let r = self.pager.page_mut(rfi);
                init_page(r, INTERNAL, t, IC - m);
                put_u64(r, INTERNAL_CHILD0, right_child0);
                r[INTERNAL_PAIRS..INTERNAL_PAIRS + 16 * (IC - m)]
                    .copy_from_slice(&pairs[16 * (m + 1)..]);
            }
            {
                let l = self.pager.page_mut(e.frame);
                l[INTERNAL_PAIRS..INTERNAL_PAIRS + 16 * m].copy_from_slice(&pairs[..16 * m]);
                l[INTERNAL_PAIRS + 16 * m..INTERNAL_PAIRS + 16 * IC].fill(0);
                put_u32(l, 8, m as u32);
            }
            self.pager.stats.internal_splits += 1;
            sep = up;
            child = rp;
            left = e.page;
        }
        self.pager.header.tables[t].rows += 1;
        Ok(true)
    }
}

fn init_page(b: &mut [u8], kind: u32, t: usize, n: usize) {
    put_u32(b, 0, kind);
    put_u32(b, 4, t as u32);
    put_u32(b, 8, n as u32);
}

/// Writes `row` (i64 columns) starting at byte `off`.
fn write_row(b: &mut [u8], off: usize, row: &[i64]) {
    for (c, v) in row.iter().enumerate() {
        put_i64(b, off + 8 * c, *v);
    }
}

/// A pull cursor over a table's leaf chain: a full scan (with the
/// validation of spec/format.md section 9) or a key range. Pages are
/// fetched only when the next row is pulled.
pub struct Cursor {
    table: usize,
    scan: bool,
    lo: i64,
    hi: i64,
    started: bool,
    done: bool,
    frame: usize,
    pos: usize,
    n: usize,
    next: u64,
    hops: u64,
    seen: Vec<bool>,
    prev: Option<i64>,
    total: u64,
}

impl Cursor {
    /// Full scan of table `t`.
    pub fn scan(t: usize) -> Cursor {
        Cursor::new(t, true, i64::MIN, i64::MAX)
    }

    /// Rows with `lo <= id <= hi` of table `t`.
    pub fn range(t: usize, lo: i64, hi: i64) -> Cursor {
        Cursor::new(t, false, lo, hi)
    }

    fn new(table: usize, scan: bool, lo: i64, hi: i64) -> Cursor {
        Cursor {
            table,
            scan,
            lo,
            hi,
            started: false,
            done: false,
            frame: 0,
            pos: 0,
            n: 0,
            next: 0,
            hops: 0,
            seen: Vec::new(),
            prev: None,
            total: 0,
        }
    }

    /// Pulls the next row into `row` (the table's columns); false at the end.
    pub fn next(&mut self, db: &mut Db, row: &mut Row) -> Result<bool> {
        if self.done {
            return Ok(false);
        }
        if !self.started {
            self.started = true;
            let d = db.pager.header.tables[self.table];
            if self.scan {
                self.seen = vec![false; db.pager.header.page_count as usize];
                self.next = d.first;
            } else {
                if self.lo > self.hi || d.root == 0 {
                    self.done = true;
                    return Ok(false);
                }
                let (_, fi) = db.descend(self.table, self.lo, false)?;
                let b = db.pager.page(fi);
                self.frame = fi;
                self.n = page_count_field(b);
                self.next = leaf_next(b);
                self.pos = leaf_lower_bound(b, TABLES[self.table].row_bytes, self.n, self.lo);
            }
        }
        if self.scan {
            self.next_scan(db, row)
        } else {
            self.next_range(db, row)
        }
    }

    fn next_scan(&mut self, db: &mut Db, row: &mut Row) -> Result<bool> {
        let t = self.table;
        loop {
            if self.pos < self.n {
                read_row(db.pager.page(self.frame), TABLES[t].cols, self.pos, row);
                if let Some(prev) = self.prev {
                    if row[COL_ID] <= prev {
                        return Err(format_err("ids not increasing"));
                    }
                }
                self.prev = Some(row[COL_ID]);
                self.pos += 1;
                self.total += 1;
                db.pager.stats.rows_visited += 1;
                return Ok(true);
            }
            let p = self.next;
            if p == 0 {
                self.done = true;
                if self.total != db.pager.header.tables[t].rows {
                    return Err(format_err("row count mismatch"));
                }
                return Ok(false);
            }
            if self.seen[p as usize] {
                return Err(format_err("leaf chain cycle"));
            }
            self.seen[p as usize] = true;
            self.load(db, p)?;
        }
    }

    fn next_range(&mut self, db: &mut Db, row: &mut Row) -> Result<bool> {
        let def = &TABLES[self.table];
        loop {
            if self.pos < self.n {
                let b = db.pager.page(self.frame);
                if leaf_key(b, def.row_bytes, self.pos) > self.hi {
                    self.done = true;
                    return Ok(false);
                }
                read_row(b, def.cols, self.pos, row);
                self.pos += 1;
                db.pager.stats.rows_visited += 1;
                return Ok(true);
            }
            if self.next == 0 {
                self.done = true;
                return Ok(false);
            }
            self.hops += 1;
            if self.hops >= db.pager.header.page_count {
                return Err(format_err("leaf chain cycle"));
            }
            self.load(db, self.next)?;
        }
    }

    fn load(&mut self, db: &mut Db, p: u64) -> Result<()> {
        self.frame = db.pager.fetch(p, self.table, LEAF)?;
        let b = db.pager.page(self.frame);
        self.n = page_count_field(b);
        self.next = leaf_next(b);
        self.pos = 0;
        Ok(())
    }
}
