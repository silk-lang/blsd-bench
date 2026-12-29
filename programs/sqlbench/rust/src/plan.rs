//! Name resolution and planning (spec/m3.md sections 4 and 5).

use crate::format::{CUSTOMERS, ORDERS, TABLES};
use crate::parser::{ColRef, Kind, Name, Op, Pred, Select};
use crate::{fail, Error, Result};
use std::fmt::Write;

/// Column names per table.
pub const COLS: [&[&str]; 2] =
    [&["id", "region"], &["id", "customer_id", "day", "amount_cents", "status"]];

/// A resolved column: (table, column index).
pub type RCol = (usize, usize);

/// Slots of a joined tuple: customers columns first, then orders columns.
pub const SLOTS: usize = 7;

/// The tuple slot of a resolved column.
#[inline]
pub fn slot(rc: RCol) -> usize {
    if rc.0 == CUSTOMERS {
        rc.1
    } else {
        2 + rc.1
    }
}

pub fn err(cat: &str, off: usize) -> Error {
    fail(1, format!("{cat} at {off}: {}", message(cat)))
}

fn message(cat: &str) -> &'static str {
    match cat {
        "unknown_table" => "no such table",
        "unknown_column" => "no such column",
        "ambiguous_column" => "ambiguous column",
        "semantic" => "invalid query",
        "constraint" => "constraint violated",
        "txn" => "invalid transaction state",
        "overflow" => "integer overflow in SUM",
        _ => "error",
    }
}

pub fn table_of(n: &Name) -> Result<usize> {
    if n.text.eq_ignore_ascii_case("customers") {
        Ok(CUSTOMERS)
    } else if n.text.eq_ignore_ascii_case("orders") {
        Ok(ORDERS)
    } else {
        Err(err("unknown_table", n.off))
    }
}

fn col_index(t: usize, name: &str) -> Option<usize> {
    COLS[t].iter().position(|c| name.eq_ignore_ascii_case(c))
}

/// Resolves a column reference against the FROM tables (in order).
pub fn resolve_col(c: &ColRef, tables: &[usize]) -> Result<RCol> {
    if let Some(q) = c.qual {
        let t = match table_of(&q) {
            Ok(t) if tables.contains(&t) => t,
            _ => return Err(err("unknown_table", q.off)),
        };
        return col_index(t, c.name.text)
            .map(|i| (t, i))
            .ok_or_else(|| err("unknown_column", c.name.off));
    }
    let mut hit = None;
    for &t in tables {
        if let Some(i) = col_index(t, c.name.text) {
            if hit.is_some() {
                return Err(err("ambiguous_column", c.name.off));
            }
            hit = Some((t, i));
        }
    }
    hit.ok_or_else(|| err("unknown_column", c.name.off))
}

/// A resolved select item or ORDER BY key. `rc` is unused for COUNT(*).
#[derive(Clone, Copy, Debug)]
pub struct RItem {
    pub kind: Kind,
    pub rc: Option<RCol>,
    pub off: usize,
    pub desc: bool,
}

/// A predicate on one column of a table.
#[derive(Clone, Copy, Debug)]
pub struct Filter {
    pub col: usize,
    pub op: Op,
    pub val: i64,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Access {
    Scan,
    Lookup(i64),
    Range(i64, i64),
}

/// Access path plus the predicates still evaluated on its rows.
#[derive(Debug)]
pub struct TablePlan {
    pub table: usize,
    pub access: Access,
    pub filt: Vec<Filter>,
}

impl TablePlan {
    #[inline]
    pub fn passes(&self, r: &[i64]) -> bool {
        self.filt.iter().all(|f| f.op.test(r[f.col], f.val))
    }

    fn text(&self, out: &mut String) {
        match self.access {
            Access::Scan => out.push_str("scan"),
            Access::Lookup(k) => {
                let _ = write!(out, "lookup {k}");
            }
            Access::Range(lo, hi) => {
                let _ = write!(out, "range {lo} {hi}");
            }
        }
        if !self.filt.is_empty() {
            let _ = write!(out, " filter {}", self.filt.len());
        }
    }
}

/// Section 5.1: the access path and filters of `table` for resolved preds.
pub fn access_for(table: usize, preds: &[(RCol, Op, i64)]) -> TablePlan {
    let (mut lo, mut hi, mut narrowed) = (i64::MIN, i64::MAX, false);
    for &(rc, op, k) in preds {
        if rc != (table, 0) {
            continue;
        }
        match op {
            Op::Eq => {
                lo = lo.max(k);
                hi = hi.min(k);
                narrowed = true;
            }
            Op::Ge => {
                lo = lo.max(k);
                narrowed = true;
            }
            Op::Gt => {
                narrowed = true;
                if k == i64::MAX {
                    (lo, hi) = (i64::MAX, i64::MIN);
                } else {
                    lo = lo.max(k + 1);
                }
            }
            Op::Le => {
                hi = hi.min(k);
                narrowed = true;
            }
            Op::Lt => {
                narrowed = true;
                if k == i64::MIN {
                    (lo, hi) = (i64::MAX, i64::MIN);
                } else {
                    hi = hi.min(k - 1);
                }
            }
            Op::Ne => {}
        }
    }
    let filt = preds
        .iter()
        .filter(|p| p.0 .0 == table)
        .map(|&(rc, op, val)| Filter { col: rc.1, op, val })
        .collect();
    let access = if !narrowed {
        Access::Scan
    } else if lo == hi {
        Access::Lookup(lo)
    } else {
        Access::Range(lo, hi)
    };
    TablePlan { table, access, filt }
}

/// Resolves the WHERE predicates of an UPDATE (section 4.2).
pub fn resolve_preds(preds: &[Pred], tables: &[usize]) -> Result<Vec<(RCol, Op, i64)>> {
    preds.iter().map(|p| Ok((resolve_col(&p.col, tables)?, p.op, p.val))).collect()
}

/// A resolved and planned SELECT.
#[derive(Debug)]
pub struct Query {
    pub joined: bool,
    pub items: Vec<RItem>,
    pub group: Vec<RCol>,
    pub aggregating: bool,
    pub limit: Option<u64>,
    /// The driving table's plan (orders in a join).
    pub drive: TablePlan,
    /// The join build side (customers).
    pub build: Option<TablePlan>,
    /// Explicit plus implicit sort keys, if a sort is needed.
    pub sort: Option<Vec<RItem>>,
}

/// Section 4.1 and 5: resolves `s` and plans it.
pub fn plan_select(s: &Select) -> Result<Query> {
    let mut tables = vec![table_of(&s.from)?];
    if let Some(j) = &s.join {
        let jt = table_of(&j.table)?;
        if !(tables[0] == ORDERS && jt == CUSTOMERS) {
            return Err(err("semantic", j.table.off));
        }
        tables.push(jt);
        let is = |c: &ColRef, q: &str, n: &str| {
            c.qual.is_some_and(|x| x.text.eq_ignore_ascii_case(q))
                && c.name.text.eq_ignore_ascii_case(n)
        };
        let ok = (is(&j.a, "orders", "customer_id") && is(&j.b, "customers", "id"))
            || (is(&j.b, "orders", "customer_id") && is(&j.a, "customers", "id"));
        if !ok {
            return Err(err("semantic", j.a.off()));
        }
    }
    let ritem = |it: &crate::parser::Item| -> Result<RItem> {
        let rc = match &it.col {
            Some(c) => Some(resolve_col(c, &tables)?),
            None => None,
        };
        Ok(RItem { kind: it.kind, rc, off: it.off, desc: it.desc })
    };
    let items = s.items.iter().map(ritem).collect::<Result<Vec<_>>>()?;
    if let Some(j) = &s.join {
        resolve_col(&j.a, &tables)?;
        resolve_col(&j.b, &tables)?;
    }
    let preds = resolve_preds(&s.preds, &tables)?;
    let group = s.group.iter().map(|g| resolve_col(g, &tables)).collect::<Result<Vec<_>>>()?;
    let order = s.order.iter().map(ritem).collect::<Result<Vec<_>>>()?;

    let has_agg = items.iter().any(|it| it.kind != Kind::Col);
    if !group.is_empty() {
        if let Some(it) =
            items.iter().find(|it| it.kind == Kind::Col && !group.contains(&it.rc.unwrap()))
        {
            return Err(err("semantic", it.off));
        }
    } else if has_agg {
        if let Some(it) = items.iter().find(|it| it.kind == Kind::Col) {
            return Err(err("semantic", it.off));
        }
    }
    let agg_only = has_agg && group.is_empty();
    for k in &order {
        if agg_only {
            return Err(err("semantic", k.off));
        }
        if k.kind != Kind::Col {
            if !items.iter().any(|it| it.kind == k.kind && it.rc == k.rc) {
                return Err(err("semantic", k.off));
            }
        } else if !group.is_empty() && !group.contains(&k.rc.unwrap()) {
            return Err(err("semantic", k.off));
        }
    }
    if let Some((_, off)) = s.limit {
        if order.is_empty() {
            return Err(err("semantic", off));
        }
    }
    let aggregating = has_agg || !group.is_empty();

    // Planning (section 5).
    let driving = tables[0];
    let drive = access_for(driving, &preds);
    let build = s.join.as_ref().map(|_| access_for(CUSTOMERS, &preds));
    let mut sort_needed = !order.is_empty();
    if sort_needed && !aggregating {
        let k0 = &order[0];
        if k0.kind == Kind::Col && k0.rc == Some((driving, 0)) && !k0.desc {
            sort_needed = false;
        }
    }
    let sort = sort_needed.then(|| {
        let explicit = |rc: RCol| order.iter().any(|k| k.kind == Kind::Col && k.rc == Some(rc));
        let mut keys = order.clone();
        let implicit = |rc: RCol| RItem { kind: Kind::Col, rc: Some(rc), off: 0, desc: false };
        if aggregating {
            for &g in &group {
                if !explicit(g) {
                    keys.push(implicit(g));
                }
            }
        } else if !explicit((driving, 0)) {
            keys.push(implicit((driving, 0)));
        }
        keys
    });
    Ok(Query {
        joined: s.join.is_some(),
        items,
        group,
        aggregating,
        limit: s.limit.map(|l| l.0),
        drive,
        build,
        sort,
    })
}

impl Query {
    /// The EXPLAIN text (section 5).
    pub fn explain(&self) -> String {
        let mut out = String::new();
        if let Some(b) = &self.build {
            out.push_str("build customers ");
            b.text(&mut out);
            out.push_str("\nprobe orders ");
        } else {
            let _ = write!(out, "from {} ", TABLES[self.drive.table].name);
        }
        self.drive.text(&mut out);
        out.push('\n');
        if self.aggregating {
            let aggs = self.items.iter().filter(|it| it.kind != Kind::Col).count();
            let _ = writeln!(out, "aggregate keys={} aggs={aggs}", self.group.len());
        }
        if let Some(k) = &self.sort {
            let _ = writeln!(out, "sort keys={}", k.len());
        }
        if let Some(n) = self.limit {
            let _ = writeln!(out, "limit {n}");
        }
        let _ = writeln!(out, "output columns={}", self.items.len());
        out
    }
}
