//! SQL script parser (spec/m3.md section 3). Produces unresolved
//! statements; names are resolved just before each statement runs.

use crate::lexer::{lex, Tok, Token};
use crate::{fail, Error, Result};

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Op {
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
}

impl Op {
    #[inline]
    pub fn test(self, v: i64, k: i64) -> bool {
        match self {
            Op::Eq => v == k,
            Op::Ne => v != k,
            Op::Lt => v < k,
            Op::Le => v <= k,
            Op::Gt => v > k,
            Op::Ge => v >= k,
        }
    }
}

/// An identifier with its offset in the script.
#[derive(Clone, Copy, Debug)]
pub struct Name<'a> {
    pub text: &'a str,
    pub off: usize,
}

/// `ident ['.' ident]`. `off` is the offset of the first identifier.
#[derive(Clone, Copy, Debug)]
pub struct ColRef<'a> {
    pub qual: Option<Name<'a>>,
    pub name: Name<'a>,
}

impl ColRef<'_> {
    pub fn off(&self) -> usize {
        self.qual.map_or(self.name.off, |q| q.off)
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    Col,
    Sum,
    Count,
}

/// A select-list item or an ORDER BY key.
#[derive(Clone, Copy, Debug)]
pub struct Item<'a> {
    pub kind: Kind,
    /// The column (None for COUNT(*)).
    pub col: Option<ColRef<'a>>,
    pub off: usize,
    pub desc: bool,
}

#[derive(Clone, Copy, Debug)]
pub struct Pred<'a> {
    pub col: ColRef<'a>,
    pub op: Op,
    pub val: i64,
}

#[derive(Debug)]
pub struct Join<'a> {
    pub table: Name<'a>,
    pub a: ColRef<'a>,
    pub b: ColRef<'a>,
}

#[derive(Debug)]
pub struct Select<'a> {
    pub explain: bool,
    pub items: Vec<Item<'a>>,
    pub from: Name<'a>,
    pub join: Option<Join<'a>>,
    pub preds: Vec<Pred<'a>>,
    pub group: Vec<ColRef<'a>>,
    pub order: Vec<Item<'a>>,
    /// (value, offset of the LIMIT keyword)
    pub limit: Option<(u64, usize)>,
}

#[derive(Debug)]
pub struct Tuple {
    pub off: usize,
    pub vals: Vec<i64>,
}

#[derive(Debug)]
pub enum Stmt<'a> {
    Select(Select<'a>),
    Insert { table: Name<'a>, tuples: Vec<Tuple> },
    Update { off: usize, table: Name<'a>, sets: Vec<(Name<'a>, i64)>, preds: Vec<Pred<'a>> },
    Begin(usize),
    Commit(usize),
    Rollback(usize),
}

struct Parser<'a> {
    sql: &'a str,
    toks: Vec<Token>,
    pos: usize,
}

fn range_err(off: usize) -> Error {
    fail(1, format!("range at {off}: integer literal too large"))
}

impl<'a> Parser<'a> {
    fn peek(&self) -> Token {
        self.toks[self.pos]
    }
    fn unexpected(&self) -> Error {
        fail(1, format!("syntax at {}: unexpected token", self.peek().off))
    }
    fn expect(&mut self, k: Tok) -> Result<Token> {
        let t = self.peek();
        if t.kind != k {
            return Err(self.unexpected());
        }
        self.pos += 1;
        Ok(t)
    }
    fn eat(&mut self, k: Tok) -> bool {
        if self.peek().kind == k {
            self.pos += 1;
            true
        } else {
            false
        }
    }
    fn ident(&mut self) -> Result<Name<'a>> {
        let t = self.expect(Tok::Ident)?;
        Ok(Name { text: &self.sql[t.off..t.off + t.len], off: t.off })
    }
    fn colref(&mut self) -> Result<ColRef<'a>> {
        let a = self.ident()?;
        if self.eat(Tok::Dot) {
            let b = self.ident()?;
            return Ok(ColRef { qual: Some(a), name: b });
        }
        Ok(ColRef { qual: None, name: a })
    }
    fn lit(&mut self) -> Result<i64> {
        let neg = self.eat(Tok::Minus);
        let t = self.expect(Tok::Int)?;
        if !neg && t.mag > i64::MAX as u64 {
            return Err(range_err(t.off));
        }
        Ok(if neg { (t.mag as i64).wrapping_neg() } else { t.mag as i64 })
    }
    fn agg_or_col(&mut self) -> Result<Item<'a>> {
        let t = self.peek();
        match t.kind {
            Tok::Sum => {
                self.pos += 1;
                self.expect(Tok::LParen)?;
                let c = self.colref()?;
                self.expect(Tok::RParen)?;
                Ok(Item { kind: Kind::Sum, col: Some(c), off: t.off, desc: false })
            }
            Tok::Count => {
                self.pos += 1;
                self.expect(Tok::LParen)?;
                self.expect(Tok::Star)?;
                self.expect(Tok::RParen)?;
                Ok(Item { kind: Kind::Count, col: None, off: t.off, desc: false })
            }
            Tok::Ident => {
                let c = self.colref()?;
                Ok(Item { kind: Kind::Col, col: Some(c), off: c.off(), desc: false })
            }
            _ => Err(self.unexpected()),
        }
    }
    fn preds(&mut self) -> Result<Vec<Pred<'a>>> {
        let mut out = Vec::new();
        loop {
            let col = self.colref()?;
            let op = match self.peek().kind {
                Tok::Eq => Op::Eq,
                Tok::Ne => Op::Ne,
                Tok::Lt => Op::Lt,
                Tok::Le => Op::Le,
                Tok::Gt => Op::Gt,
                Tok::Ge => Op::Ge,
                _ => return Err(self.unexpected()),
            };
            self.pos += 1;
            let val = self.lit()?;
            out.push(Pred { col, op, val });
            if !self.eat(Tok::And) {
                return Ok(out);
            }
        }
    }
    fn select(&mut self, explain: bool) -> Result<Select<'a>> {
        let mut items = Vec::new();
        loop {
            items.push(self.agg_or_col()?);
            if !self.eat(Tok::Comma) {
                break;
            }
        }
        self.expect(Tok::From)?;
        let from = self.ident()?;
        let mut join = None;
        if self.eat(Tok::Join) {
            let table = self.ident()?;
            self.expect(Tok::On)?;
            let a = self.colref()?;
            self.expect(Tok::Eq)?;
            let b = self.colref()?;
            join = Some(Join { table, a, b });
        }
        let preds = if self.eat(Tok::Where) { self.preds()? } else { Vec::new() };
        let mut group = Vec::new();
        if self.eat(Tok::Group) {
            self.expect(Tok::By)?;
            loop {
                group.push(self.colref()?);
                if !self.eat(Tok::Comma) {
                    break;
                }
            }
        }
        let mut order = Vec::new();
        if self.eat(Tok::Order) {
            self.expect(Tok::By)?;
            loop {
                let mut k = self.agg_or_col()?;
                if self.eat(Tok::Desc) {
                    k.desc = true;
                } else {
                    self.eat(Tok::Asc);
                }
                order.push(k);
                if !self.eat(Tok::Comma) {
                    break;
                }
            }
        }
        let mut limit = None;
        if self.peek().kind == Tok::Limit {
            let off = self.peek().off;
            self.pos += 1;
            let t = self.expect(Tok::Int)?;
            if t.mag > i64::MAX as u64 {
                return Err(range_err(t.off));
            }
            limit = Some((t.mag, off));
        }
        Ok(Select { explain, items, from, join, preds, group, order, limit })
    }
    fn stmt(&mut self) -> Result<Stmt<'a>> {
        let t = self.peek();
        match t.kind {
            Tok::Select => {
                self.pos += 1;
                Ok(Stmt::Select(self.select(false)?))
            }
            Tok::Explain => {
                self.pos += 1;
                self.expect(Tok::Select)?;
                Ok(Stmt::Select(self.select(true)?))
            }
            Tok::Insert => {
                self.pos += 1;
                self.expect(Tok::Into)?;
                let table = self.ident()?;
                self.expect(Tok::Values)?;
                let mut tuples = Vec::new();
                loop {
                    let lp = self.expect(Tok::LParen)?;
                    let mut vals = vec![self.lit()?];
                    while self.eat(Tok::Comma) {
                        vals.push(self.lit()?);
                    }
                    self.expect(Tok::RParen)?;
                    tuples.push(Tuple { off: lp.off, vals });
                    if !self.eat(Tok::Comma) {
                        break;
                    }
                }
                Ok(Stmt::Insert { table, tuples })
            }
            Tok::Update => {
                self.pos += 1;
                let table = self.ident()?;
                self.expect(Tok::Set)?;
                let mut sets = Vec::new();
                loop {
                    let c = self.ident()?;
                    self.expect(Tok::Eq)?;
                    sets.push((c, self.lit()?));
                    if !self.eat(Tok::Comma) {
                        break;
                    }
                }
                let preds = if self.eat(Tok::Where) { self.preds()? } else { Vec::new() };
                Ok(Stmt::Update { off: t.off, table, sets, preds })
            }
            Tok::Begin => {
                self.pos += 1;
                Ok(Stmt::Begin(t.off))
            }
            Tok::Commit => {
                self.pos += 1;
                Ok(Stmt::Commit(t.off))
            }
            Tok::Rollback => {
                self.pos += 1;
                Ok(Stmt::Rollback(t.off))
            }
            _ => Err(self.unexpected()),
        }
    }
}

/// Lexes and parses a whole script.
pub fn parse(sql: &str) -> Result<Vec<Stmt<'_>>> {
    let mut p = Parser { sql, toks: lex(sql)?, pos: 0 };
    let mut out = vec![p.stmt()?];
    while p.eat(Tok::Semi) {
        if p.peek().kind == Tok::Eof {
            break;
        }
        out.push(p.stmt()?);
    }
    p.expect(Tok::Eof)?;
    Ok(out)
}
