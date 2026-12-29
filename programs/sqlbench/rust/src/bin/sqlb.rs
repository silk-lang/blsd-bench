//! Thin CLI over the sqlb library (spec/m2.md section 1, spec/m3.md section 1).

use sqlb::btree::{Cursor, Db};
use sqlb::csv::{insert_csv, parse_i64, read_file};
use sqlb::exec::{Engine, Out};
use sqlb::format::{table_id, CUSTOMERS, NCOLS, ORDERS, TABLES};
use sqlb::pager::{Pager, Stats};
use sqlb::{check, fail, parser, trace, Error, Result};
use std::io::Write;
use std::process::exit;

const USAGE: &str =
    "usage: sqlb [--stats] load DB CUSTOMERS_CSV ORDERS_CSV | append DB TABLE CSV | \
                     query DB SCRIPT | get DB TABLE KEY | range DB TABLE LO HI | check DB | \
                     trace DB TRACE [LATFILE]";

fn usage(msg: &str) -> Error {
    fail(2, format!("usage: {msg}"))
}

fn table_arg(name: &str) -> Result<usize> {
    table_id(name).ok_or_else(|| usage(&format!("unknown table {name}")))
}

fn key_arg(s: &str) -> Result<i64> {
    parse_i64(s).ok_or_else(|| usage(&format!("malformed key {s}")))
}

fn load(db: &str, customers: &str, orders: &str) -> Result<Stats> {
    let mut db = Db::new(Pager::create(db)?);
    insert_csv(&mut db, CUSTOMERS, &read_file(customers)?)?;
    insert_csv(&mut db, ORDERS, &read_file(orders)?)?;
    db.pager.flush()?;
    Ok(db.pager.stats)
}

fn append(db: &str, table: &str, csv: &str) -> Result<Stats> {
    let t = table_arg(table)?;
    let mut db = Db::new(Pager::open(db, true)?);
    insert_csv(&mut db, t, &read_file(csv)?)?;
    db.pager.flush()?;
    Ok(db.pager.stats)
}

fn query(db: &str, sql: &str) -> Result<Stats> {
    let stmts = parser::parse(sql)?;
    let db = Db::new(Pager::open(db, true)?);
    let db = Engine::new(db, std::io::stdout().lock()).run(&stmts)?;
    Ok(db.pager.stats)
}

fn get(db: &str, table: &str, key: &str) -> Result<Stats> {
    let (t, k) = (table_arg(table)?, key_arg(key)?);
    let mut db = Db::new(Pager::open(db, false)?);
    let mut row = [0i64; NCOLS];
    let mut out = Out::new(std::io::stdout().lock());
    if db.get(t, k, &mut row)? {
        out.row(&row[..TABLES[t].cols]);
    }
    out.finish()?;
    Ok(db.pager.stats)
}

fn range(db: &str, table: &str, lo: &str, hi: &str) -> Result<Stats> {
    let (t, lo, hi) = (table_arg(table)?, key_arg(lo)?, key_arg(hi)?);
    let mut db = Db::new(Pager::open(db, false)?);
    let mut out = Out::new(std::io::stdout().lock());
    let mut c = Cursor::range(t, lo, hi);
    let mut row = [0i64; NCOLS];
    while c.next(&mut db, &mut row)? {
        out.row(&row[..TABLES[t].cols]);
    }
    out.finish()?;
    Ok(db.pager.stats)
}

fn trace_cmd(db: &str, trace_file: &str, lat_file: Option<&str>) -> Result<Stats> {
    let text = read_file(trace_file)?;
    trace::check_text(&text)?;
    let db = Db::new(Pager::open(db, true)?);
    let o = trace::run(db, &text, lat_file.is_some())?;
    if let Some(path) = lat_file {
        let mut s = String::with_capacity(o.lat.len() * 8);
        for v in &o.lat {
            s.push_str(&v.to_string());
            s.push('\n');
        }
        std::fs::write(path, s).map_err(|_| fail(2, format!("io: cannot write {path}")))?;
    }
    let mut out = Out::new(std::io::stdout().lock());
    let line = format!("digest {:016x} rows {} ops {}\n", o.digest, o.rows, o.ops);
    out.bytes(line.as_bytes());
    out.finish()?;
    let _ = writeln!(std::io::stderr(), "batch_ns {}", o.batch_ns);
    Ok(o.stats)
}

fn check_cmd(db: &str) -> Result<Stats> {
    let pager = Pager::open(db, false)?;
    let (c, o, p) = check::check(&pager)?;
    let mut out = Out::new(std::io::stdout().lock());
    let line = format!("ok customers={c} orders={o} pages={p}\n");
    out.bytes(line.as_bytes());
    out.finish()?;
    Ok(pager.stats)
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let mut a: Vec<&str> = args.iter().map(|s| s.as_str()).collect();
    let stats = a.first() == Some(&"--stats");
    if stats {
        a.remove(0);
    }
    let r = match a.as_slice() {
        ["load", db, c, o] => load(db, c, o),
        ["append", db, t, csv] => append(db, t, csv),
        ["query", db, sql] => query(db, sql),
        ["get", db, t, k] => get(db, t, k),
        ["range", db, t, lo, hi] => range(db, t, lo, hi),
        ["check", db] => check_cmd(db),
        ["trace", db, tr] => trace_cmd(db, tr, None),
        ["trace", db, tr, lat] => trace_cmd(db, tr, Some(lat)),
        _ => Err(fail(2, USAGE.into())),
    };
    match r {
        Ok(s) => {
            if stats {
                eprintln!("{}", s.line());
            }
        }
        Err(e) => {
            eprintln!("error: {e}");
            exit(e.code)
        }
    }
}
