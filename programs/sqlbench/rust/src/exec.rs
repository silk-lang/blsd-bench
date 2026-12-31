//! Script execution: access paths through the write buffer, hash join,
//! hash aggregation, sort, limit, INSERT, UPDATE and transactions
//! (spec/m3.md sections 1, 5.2 and 6).

use crate::btree::{read_row, Cursor, Db};
use crate::format::{Row, CUSTOMERS, NCOLS, ORDERS, TABLES};
use crate::hash::{mix64, IntMap};
use crate::parser::{Kind, Name, Pred, Select, Stmt, Tuple};
use crate::plan::{
    access_for, err, plan_select, resolve_preds, slot, table_of, Access, Query, RItem, TablePlan,
    COLS, SLOTS,
};
use crate::{fail, Result};
use std::cmp::Ordering;
use std::fmt::NumBuffer;
use std::io::{BufWriter, Write};

/// Buffered stdout writer.
pub struct Out<W: Write> {
    w: BufWriter<W>,
    err: bool,
}

impl<W: Write> Out<W> {
    /// Wraps `w` in a 64 KiB buffer.
    pub fn new(w: W) -> Out<W> {
        Out { w: BufWriter::with_capacity(65536, w), err: false }
    }

    /// Writes one row as decimal columns separated by `,` plus LF.
    pub fn row(&mut self, r: &[i64]) {
        for (i, v) in r.iter().enumerate() {
            if i > 0 {
                self.put(b",");
            }
            self.i64(*v);
        }
        self.put(b"\n");
    }

    /// Writes raw bytes.
    pub fn bytes(&mut self, b: &[u8]) {
        self.put(b);
    }

    /// Flushes; fails if any write failed.
    pub fn finish(mut self) -> Result<()> {
        if self.w.flush().is_err() || self.err {
            return Err(fail(2, "io: cannot write stdout".into()));
        }
        Ok(())
    }

    /// Flushes the buffer into the inner writer (errors are kept for `finish`).
    pub fn flush(&mut self) {
        if self.w.flush().is_err() {
            self.err = true;
        }
    }

    /// The inner writer.
    pub fn get_ref(&self) -> &W {
        self.w.get_ref()
    }

    fn put(&mut self, b: &[u8]) {
        if self.w.write_all(b).is_err() {
            self.err = true;
        }
    }

    fn i64(&mut self, v: i64) {
        self.put(v.format_into(&mut NumBuffer::new()).as_bytes());
    }
}

/// A writer that feeds every byte to 64-bit FNV-1a and counts LF bytes
/// (spec/m4.md section 2.3).
pub struct Fnv {
    pub hash: u64,
    pub lines: u64,
}

impl Default for Fnv {
    fn default() -> Fnv {
        Fnv { hash: 0xcbf29ce484222325, lines: 0 }
    }
}

impl Write for Fnv {
    fn write(&mut self, buf: &[u8]) -> std::io::Result<usize> {
        let mut h = self.hash;
        for &b in buf {
            h = (h ^ b as u64).wrapping_mul(0x100000001b3);
            self.lines += (b == b'\n') as u64;
        }
        self.hash = h;
        Ok(buf.len())
    }

    fn flush(&mut self) -> std::io::Result<()> {
        Ok(())
    }
}

// ------------------------------------------------------------------ write buffer

/// A buffered row and whether its key is new (not in the tree).
struct Buffered {
    row: Row,
    new: bool,
}

/// Per-table write buffers of one transaction (section 6.1).
#[derive(Default)]
pub struct Txn {
    rows: [IntMap<i64, Buffered>; 2],
    /// Buffered keys not in the tree, sorted when `sorted[t]` is set.
    new_keys: [Vec<i64>; 2],
    sorted: [bool; 2],
}

impl Txn {
    fn is_empty(&self) -> bool {
        self.rows[0].is_empty() && self.rows[1].is_empty()
    }

    fn get(&self, t: usize, k: i64) -> Option<&Row> {
        self.rows[t].get(&k).map(|b| &b.row)
    }

    /// Re-sorts the new keys of table `t` if they changed.
    fn prepare(&mut self, t: usize) {
        if !self.sorted[t] {
            self.new_keys[t].sort_unstable();
            self.sorted[t] = true;
        }
    }

    fn insert_new(&mut self, t: usize, row: Row) {
        self.rows[t].insert(row[0], Buffered { row, new: true });
        self.new_keys[t].push(row[0]);
        self.sorted[t] = false;
    }

    /// Buffers a new value for an existing (tree or buffered) key.
    fn update(&mut self, t: usize, row: Row) {
        self.rows[t]
            .entry(row[0])
            .and_modify(|b| b.row = row)
            .or_insert(Buffered { row, new: false });
    }
}

// ------------------------------------------------------------------ access paths

enum Src {
    Lookup(Option<i64>),
    Tree(Cursor),
}

/// An access path merged with the transaction's buffered rows. The
/// buffer is read through `txn` on every pull; for scans and ranges the
/// caller must have called `Txn::prepare` for the table first.
struct AccessIter {
    table: usize,
    src: Src,
    merge: bool,
    /// Range of `new_keys[table]` that falls in [lo, hi].
    ni: usize,
    nend: usize,
    pending: Option<Row>,
    tree_done: bool,
}

impl AccessIter {
    fn new(table: usize, access: Access, txn: Option<&Txn>) -> AccessIter {
        let (src, lo, hi) = match access {
            Access::Lookup(k) => (Src::Lookup(Some(k)), 0, 0),
            Access::Scan => (Src::Tree(Cursor::scan(table)), i64::MIN, i64::MAX),
            Access::Range(lo, hi) => (Src::Tree(Cursor::range(table, lo, hi)), lo, hi),
        };
        let mut it = AccessIter {
            table,
            src,
            merge: false,
            ni: 0,
            nend: 0,
            pending: None,
            tree_done: false,
        };
        if let (Src::Tree(_), Some(txn)) = (&it.src, txn) {
            if !txn.rows[table].is_empty() {
                debug_assert!(txn.sorted[table]);
                let keys = &txn.new_keys[table];
                it.merge = true;
                it.ni = keys.partition_point(|&k| k < lo);
                it.nend = keys.partition_point(|&k| k <= hi).max(it.ni);
            }
        }
        it
    }

    /// Pulls the next row into `row`; false at the end.
    fn next(&mut self, db: &mut Db, txn: Option<&Txn>, row: &mut Row) -> Result<bool> {
        let t = self.table;
        let cur = match &mut self.src {
            Src::Lookup(k) => {
                let Some(k) = k.take() else { return Ok(false) };
                if let Some(r) = txn.and_then(|x| x.get(t, k)) {
                    *row = *r;
                    db.pager.stats.rows_visited += 1;
                    return Ok(true);
                }
                return match db.lookup(t, k)? {
                    Some((fi, i)) => {
                        read_row(db.pager.page(fi), TABLES[t].cols, i, row);
                        db.pager.stats.rows_visited += 1;
                        Ok(true)
                    }
                    None => Ok(false),
                };
            }
            Src::Tree(c) => c,
        };
        if !self.merge {
            return cur.next(db, row);
        }
        let Some(txn) = txn else { unreachable!("merge without a transaction") };
        if self.pending.is_none() && !self.tree_done {
            let mut r = [0i64; NCOLS];
            if cur.next(db, &mut r)? {
                self.pending = Some(r);
            } else {
                self.tree_done = true;
            }
        }
        let nk = (self.ni < self.nend).then(|| txn.new_keys[t][self.ni]);
        match (self.pending, nk) {
            (None, None) => Ok(false),
            (p, Some(k)) if p.is_none_or(|p| k < p[0]) => {
                self.ni += 1;
                db.pager.stats.rows_visited += 1;
                *row = txn.rows[t][&k].row;
                Ok(true)
            }
            (Some(p), _) => {
                self.pending = None;
                *row = txn.get(t, p[0]).copied().unwrap_or(p);
                Ok(true)
            }
            (None, Some(_)) => unreachable!(),
        }
    }
}

/// Lookup through the buffer that does not count toward rows_visited
/// (constraint checks, section 6.2).
fn exists(db: &mut Db, txn: &Txn, t: usize, k: i64) -> Result<bool> {
    if txn.rows[t].contains_key(&k) {
        return Ok(true);
    }
    Ok(db.lookup(t, k)?.is_some())
}

// ------------------------------------------------------------------ SELECT pipeline

/// The row source of a SELECT: access path, filters and the join probe.
/// Produces tuples with the columns at their `slot`.
struct Source<'q> {
    it: AccessIter,
    plan: &'q TablePlan,
    build: Option<IntMap<i64, i64>>,
}

impl Source<'_> {
    fn next(&mut self, db: &mut Db, txn: Option<&Txn>, t: &mut [i64; SLOTS]) -> Result<bool> {
        let mut r = [0i64; NCOLS];
        loop {
            if !self.it.next(db, txn, &mut r)? {
                return Ok(false);
            }
            if !self.plan.passes(&r) {
                continue;
            }
            if let Some(build) = &self.build {
                let Some(&region) = build.get(&r[1]) else { continue };
                t[0] = r[1];
                t[1] = region;
            }
            if self.plan.table == CUSTOMERS {
                t[..2].copy_from_slice(&r[..2]);
            } else {
                t[2..].copy_from_slice(&r);
            }
            return Ok(true);
        }
    }
}

/// Groups in the order of their first rows, with a hash table of them. Group
/// `g` has its keys and accumulators at `g` times their number per group.
struct Groups {
    nkeys: usize,
    naccs: usize,
    keys: Vec<i64>,
    accs: Vec<i64>,
    rows: Vec<u64>,
    /// Open addressing, at most half full: groups counted from 1, 0 if free.
    slots: Vec<usize>,
}

impl Groups {
    fn new(nkeys: usize, naccs: usize) -> Groups {
        Groups {
            nkeys,
            naccs,
            keys: Vec::new(),
            accs: Vec::new(),
            rows: Vec::new(),
            slots: vec![0; 16],
        }
    }

    fn len(&self) -> usize {
        self.rows.len()
    }

    fn key(&self, g: usize) -> &[i64] {
        &self.keys[g * self.nkeys..][..self.nkeys]
    }

    fn accs(&self, g: usize) -> &[i64] {
        &self.accs[g * self.naccs..][..self.naccs]
    }

    /// Counts a row of group `g` and returns the accumulators to add it to.
    fn count_row(&mut self, g: usize) -> &mut [i64] {
        self.rows[g] += 1;
        &mut self.accs[g * self.naccs..][..self.naccs]
    }

    fn add(&mut self, key: &[i64]) -> usize {
        self.keys.extend_from_slice(key);
        self.accs.resize(self.accs.len() + self.naccs, 0);
        self.rows.push(0);
        self.len() - 1
    }

    fn find_or_add(&mut self, key: &[i64]) -> usize {
        let at = self.place(key);
        if self.slots[at] != 0 {
            return self.slots[at] - 1;
        }
        let g = self.add(key);
        self.slots[at] = g + 1;
        if self.len() * 2 > self.slots.len() {
            self.slots = vec![0; self.slots.len() * 2];
            for g in 0..self.len() {
                let at = self.place(self.key(g));
                self.slots[at] = g + 1;
            }
        }
        g
    }

    /// The slot of the group with this key, or the free one where it goes.
    fn place(&self, key: &[i64]) -> usize {
        let hash = key.iter().fold(0, |h, &k| mix64(h ^ k as u64));
        let mask = self.slots.len() - 1;
        let mut at = hash as usize & mask;
        while self.slots[at] != 0 && self.key(self.slots[at] - 1) != key {
            at = (at + 1) & mask;
        }
        at
    }
}

/// Where a sort key of an aggregated result reads its value.
enum GroupVal {
    Key(usize),
    Acc(usize),
}

fn group_val(q: &Query, k: &RItem) -> GroupVal {
    if k.kind == Kind::Col {
        GroupVal::Key(q.group.iter().position(|&g| Some(g) == k.rc).unwrap())
    } else {
        GroupVal::Acc(q.items.iter().position(|it| it.kind == k.kind && it.rc == k.rc).unwrap())
    }
}

#[inline]
fn directed(o: Ordering, desc: bool) -> Ordering {
    if desc {
        o.reverse()
    } else {
        o
    }
}

/// Runs a script's statements against an open database.
pub struct Engine<W: Write> {
    pub db: Db,
    txn: Option<Txn>,
    out: Out<W>,
}

impl<W: Write> Engine<W> {
    pub fn new(db: Db, out: W) -> Engine<W> {
        Engine { db, txn: None, out: Out::new(out) }
    }

    /// Runs the statements in order, stopping at the first error. Output
    /// written before an error is still flushed.
    pub fn run(mut self, stmts: &[Stmt]) -> Result<Db> {
        let r = self.exec(stmts);
        let flushed = self.out.finish();
        r?;
        flushed?;
        Ok(self.db)
    }

    /// Runs the statements in order in this session, stopping at the
    /// first error. Output stays buffered.
    pub fn exec(&mut self, stmts: &[Stmt]) -> Result<()> {
        for st in stmts {
            self.stmt(st)?;
        }
        Ok(())
    }

    /// Outputs the rows of a lookup or range access path of table `t`,
    /// through the open transaction's write buffer (spec/m4.md section 2).
    pub fn access(&mut self, t: usize, access: Access) -> Result<()> {
        if let (Some(txn), Access::Range(..)) = (&mut self.txn, access) {
            txn.prepare(t);
        }
        let txn = self.txn.as_ref();
        let mut it = AccessIter::new(t, access, txn);
        let mut r = [0i64; NCOLS];
        while it.next(&mut self.db, txn, &mut r)? {
            self.out.row(&r[..TABLES[t].cols]);
        }
        Ok(())
    }

    /// The output writer, after flushing the buffered bytes into it.
    pub fn output(&mut self) -> &W {
        self.out.flush();
        self.out.get_ref()
    }

    fn stmt(&mut self, st: &Stmt) -> Result<()> {
        match st {
            Stmt::Begin(off) => {
                if self.txn.is_some() {
                    return Err(err("txn", *off));
                }
                self.txn = Some(Txn::default());
            }
            Stmt::Commit(off) => {
                let t = self.txn.take().ok_or_else(|| err("txn", *off))?;
                self.commit(t)?;
            }
            Stmt::Rollback(off) => {
                self.txn.take().ok_or_else(|| err("txn", *off))?;
            }
            Stmt::Select(s) => self.select(s)?,
            Stmt::Insert { table, tuples } => {
                let auto = self.txn.is_none();
                let mut t = self.txn.take().unwrap_or_default();
                self.insert(table, tuples, &mut t)?;
                self.finish_write(t, auto)?;
            }
            Stmt::Update { off, table, sets, preds } => {
                let auto = self.txn.is_none();
                let mut t = self.txn.take().unwrap_or_default();
                self.update(*off, table, sets, preds, &mut t)?;
                self.finish_write(t, auto)?;
            }
        }
        Ok(())
    }

    fn finish_write(&mut self, t: Txn, auto: bool) -> Result<()> {
        if auto {
            self.commit(t)
        } else {
            self.txn = Some(t);
            Ok(())
        }
    }

    /// Section 6.4: customers then orders, each in ascending key order,
    /// then a flush.
    fn commit(&mut self, txn: Txn) -> Result<()> {
        if txn.is_empty() {
            return Ok(());
        }
        for t in [CUSTOMERS, ORDERS] {
            let cols = TABLES[t].cols;
            let mut rows: Vec<(&i64, &Buffered)> = txn.rows[t].iter().collect();
            rows.sort_unstable_by_key(|e| *e.0);
            for (_, b) in rows {
                if b.new {
                    if !self.db.insert(t, &b.row[..cols])? {
                        return Err(fail(2, "format: duplicate key on commit".into()));
                    }
                } else {
                    self.db.update_in_place(t, &b.row[..cols])?;
                }
            }
        }
        self.db.pager.flush()
    }

    fn insert(&mut self, table: &Name, tuples: &[Tuple], txn: &mut Txn) -> Result<()> {
        let t = table_of(table)?;
        let cols = TABLES[t].cols;
        if let Some(tp) = tuples.iter().find(|tp| tp.vals.len() != cols) {
            return Err(err("semantic", tp.off));
        }
        for tp in tuples {
            let mut row = [0i64; NCOLS];
            row[..cols].copy_from_slice(&tp.vals);
            if row[0] < 1
                || (t == ORDERS && !exists(&mut self.db, txn, CUSTOMERS, row[1])?)
                || exists(&mut self.db, txn, t, row[0])?
            {
                return Err(err("constraint", tp.off));
            }
            txn.insert_new(t, row);
        }
        Ok(())
    }

    fn update(
        &mut self,
        off: usize,
        table: &Name,
        sets: &[(Name, i64)],
        preds: &[Pred],
        txn: &mut Txn,
    ) -> Result<()> {
        let t = table_of(table)?;
        let mut cols: Vec<(usize, i64)> = Vec::with_capacity(sets.len());
        for (name, val) in sets {
            let ci = COLS[t]
                .iter()
                .position(|c| name.text.eq_ignore_ascii_case(c))
                .ok_or_else(|| err("unknown_column", name.off))?;
            if ci == 0 || cols.iter().any(|c| c.0 == ci) {
                return Err(err("semantic", name.off));
            }
            cols.push((ci, *val));
        }
        let preds = resolve_preds(preds, &[t])?;
        let plan = access_for(t, &preds);
        txn.prepare(t);
        let mut it = AccessIter::new(t, plan.access, Some(txn));
        let mut rows = Vec::new();
        let mut r = [0i64; NCOLS];
        while it.next(&mut self.db, Some(txn), &mut r)? {
            if plan.passes(&r) {
                rows.push(r);
            }
        }
        for r in rows {
            let mut new = r;
            for &(ci, v) in &cols {
                new[ci] = v;
            }
            if t == ORDERS && new[1] != r[1] && !exists(&mut self.db, txn, CUSTOMERS, new[1])? {
                return Err(err("constraint", off));
            }
            txn.update(t, new);
        }
        Ok(())
    }

    fn select(&mut self, s: &Select) -> Result<()> {
        let q = plan_select(s)?;
        if s.explain {
            self.out.bytes(q.explain().as_bytes());
            return Ok(());
        }
        if q.limit == Some(0) {
            return Ok(());
        }
        if let Some(txn) = &mut self.txn {
            txn.prepare(CUSTOMERS);
            txn.prepare(ORDERS);
        }
        let txn = self.txn.as_ref();
        let db = &mut self.db;
        let build = match &q.build {
            Some(b) => {
                let mut map = IntMap::default();
                let mut it = AccessIter::new(CUSTOMERS, b.access, txn);
                let mut r = [0i64; NCOLS];
                while it.next(db, txn, &mut r)? {
                    if b.passes(&r) {
                        map.insert(r[0], r[1]);
                    }
                }
                Some(map)
            }
            None => None,
        };
        let mut src = Source {
            it: AccessIter::new(q.drive.table, q.drive.access, txn),
            plan: &q.drive,
            build,
        };
        let out = &mut self.out;
        if q.aggregating {
            return aggregate(&q, &mut src, db, txn, out);
        }
        let item_slots: Vec<usize> = q.items.iter().map(|it| slot(it.rc.unwrap())).collect();
        let mut t = [0i64; SLOTS];
        let emit = |out: &mut Out<W>, t: &[i64; SLOTS]| {
            for (i, &s) in item_slots.iter().enumerate() {
                if i > 0 {
                    out.put(b",");
                }
                out.i64(t[s]);
            }
            out.put(b"\n");
        };
        if let Some(keys) = &q.sort {
            let mut rows: Vec<[i64; SLOTS]> = Vec::new();
            while src.next(db, txn, &mut t)? {
                rows.push(t);
            }
            let keys: Vec<(usize, bool)> =
                keys.iter().map(|k| (slot(k.rc.unwrap()), k.desc)).collect();
            rows.sort_unstable_by(|a, b| {
                for &(s, desc) in &keys {
                    let o = a[s].cmp(&b[s]);
                    if o != Ordering::Equal {
                        return directed(o, desc);
                    }
                }
                Ordering::Equal
            });
            let n = q.limit.map_or(rows.len(), |l| rows.len().min(l as usize));
            for r in &rows[..n] {
                emit(out, r);
            }
            return Ok(());
        }
        let mut n = 0u64;
        while src.next(db, txn, &mut t)? {
            emit(out, &t);
            n += 1;
            if q.limit.is_some_and(|l| n >= l) {
                break;
            }
        }
        Ok(())
    }
}

/// Hash aggregation, then the optional sort and limit, then output.
fn aggregate<W: Write>(
    q: &Query,
    src: &mut Source,
    db: &mut Db,
    txn: Option<&Txn>,
    out: &mut Out<W>,
) -> Result<()> {
    let n = q.items.len();
    let group_slots: Vec<usize> = q.group.iter().map(|&g| slot(g)).collect();
    // (kind, slot) per item; the slot is unused for COUNT(*).
    let aggs: Vec<(Kind, usize)> =
        q.items.iter().map(|it| (it.kind, it.rc.map_or(0, slot))).collect();
    let mut groups = Groups::new(group_slots.len(), n);
    if q.group.is_empty() {
        groups.add(&[]);
    }
    let mut key: Vec<i64> = Vec::with_capacity(group_slots.len());
    let mut t = [0i64; SLOTS];
    while src.next(db, txn, &mut t)? {
        let gi = if group_slots.is_empty() {
            0
        } else {
            key.clear();
            key.extend(group_slots.iter().map(|&s| t[s]));
            groups.find_or_add(&key)
        };
        let acc = groups.count_row(gi);
        for (i, &(kind, s)) in aggs.iter().enumerate() {
            match kind {
                Kind::Sum => {
                    acc[i] =
                        acc[i].checked_add(t[s]).ok_or_else(|| err("overflow", q.items[i].off))?;
                }
                Kind::Count => acc[i] += 1,
                Kind::Col => {}
            }
        }
    }
    let mut order: Vec<usize> = (0..groups.len()).collect();
    if let Some(keys) = &q.sort {
        let keys: Vec<(GroupVal, bool)> = keys.iter().map(|k| (group_val(q, k), k.desc)).collect();
        order.sort_unstable_by(|&a, &b| {
            for (v, desc) in &keys {
                let o = match *v {
                    GroupVal::Key(i) => groups.key(a)[i].cmp(&groups.key(b)[i]),
                    GroupVal::Acc(i) => groups.accs(a)[i].cmp(&groups.accs(b)[i]),
                };
                if o != Ordering::Equal {
                    return directed(o, *desc);
                }
            }
            Ordering::Equal
        });
    }
    let cols: Vec<GroupVal> = q
        .items
        .iter()
        .enumerate()
        .map(|(i, it)| if it.kind == Kind::Col { group_val(q, it) } else { GroupVal::Acc(i) })
        .collect();
    let limit = q.limit.map_or(order.len(), |l| order.len().min(l as usize));
    for &g in &order[..limit] {
        for (i, v) in cols.iter().enumerate() {
            if i > 0 {
                out.put(b",");
            }
            match *v {
                GroupVal::Key(k) => out.i64(groups.key(g)[k]),
                GroupVal::Acc(a) if q.items[a].kind == Kind::Sum && groups.rows[g] == 0 => {
                    out.put(b"NULL")
                }
                GroupVal::Acc(a) => out.i64(groups.accs(g)[a]),
            }
        }
        out.put(b"\n");
    }
    Ok(())
}
