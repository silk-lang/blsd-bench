//! expr EXPRESSION (spec/standard.md). Option parsing does not apply.

use crate::shared::diag;
use crate::shared::numconv;
use crate::shared::stream;

const LEVELS: [&[&[u8]]; 5] =
    [&[b"|"], &[b"&"], &[b"=", b"!=", b"<", b"<=", b">", b">="], &[b"+", b"-"], &[b"*", b"/", b"%"]];

enum Node<'a> {
    Value(&'a [u8]),
    Op(&'a [u8], Box<Node<'a>>, Box<Node<'a>>),
}

fn fail(msg: &str) -> i32 {
    diag::error(msg.as_bytes());
    2
}

struct Parser<'a> {
    toks: &'a [Vec<u8>],
    pos: usize,
}

impl<'a> Parser<'a> {
    fn peek(&self) -> Option<&'a [u8]> {
        self.toks.get(self.pos).map(|t| &t[..])
    }

    fn take(&mut self) -> Option<&'a [u8]> {
        let t = self.peek();
        self.pos += 1;
        t
    }

    fn parse(&mut self, level: usize) -> Result<Node<'a>, i32> {
        if level == LEVELS.len() {
            return match self.take() {
                None | Some(b")") => Err(fail("syntax error")),
                Some(b"(") => {
                    let node = self.parse(0)?;
                    match self.take() {
                        Some(b")") => Ok(node),
                        _ => Err(fail("syntax error")),
                    }
                }
                Some(t) => Ok(Node::Value(t)),
            };
        }
        let mut node = self.parse(level + 1)?;
        while let Some(op) = self.peek().filter(|t| LEVELS[level].contains(t)) {
            self.pos += 1;
            node = Node::Op(op, Box::new(node), Box::new(self.parse(level + 1)?));
        }
        Ok(node)
    }
}

/// Empty or an integer equal to 0.
fn null(v: &[u8]) -> bool {
    v.is_empty() || numconv::parse_int(v) == Some(0)
}

fn eval(node: &Node) -> Result<Vec<u8>, i32> {
    let (op, l, r) = match node {
        Node::Value(v) => return Ok(v.to_vec()),
        Node::Op(op, l, r) => (op, l, r),
    };
    let (a, b) = (eval(l)?, eval(r)?);
    let op = &op[..];
    if op == b"|" {
        return Ok(if !null(&a) { a } else if !null(&b) { b } else { b"0".to_vec() });
    }
    if op == b"&" {
        return Ok(if !null(&a) && !null(&b) { a } else { b"0".to_vec() });
    }
    if LEVELS[2].contains(&op) {
        let ord = match (numconv::parse_int(&a), numconv::parse_int(&b)) {
            (Some(x), Some(y)) => x.cmp(&y),
            _ => a.cmp(&b),
        };
        let res = match op {
            b"=" => ord.is_eq(),
            b"!=" => ord.is_ne(),
            b"<" => ord.is_lt(),
            b"<=" => ord.is_le(),
            b">" => ord.is_gt(),
            _ => ord.is_ge(),
        };
        return Ok(if res { b"1" } else { b"0" }.to_vec());
    }
    let num = |v: &[u8]| numconv::parse_int(v).ok_or_else(|| fail("non-integer argument"));
    let (x, y) = (num(&a)?, num(&b)?);
    if (op == b"/" || op == b"%") && y == 0 {
        return Err(fail("division by zero"));
    }
    let v = match op {
        b"+" => x.checked_add(y),
        b"-" => x.checked_sub(y),
        b"*" => x.checked_mul(y),
        b"/" => x.checked_div(y),
        _ => x.checked_rem(y),
    };
    Ok(v.ok_or_else(|| fail("integer overflow"))?.to_string().into_bytes())
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let mut parser = Parser { toks: &args[1..], pos: 0 };
    let tree = parser.parse(0)?;
    if parser.pos != parser.toks.len() {
        return Err(fail("syntax error"));
    }
    let result = eval(&tree)?;
    stream::out(&result);
    stream::out_byte(b'\n');
    Ok(if null(&result) { 1 } else { 0 })
}
