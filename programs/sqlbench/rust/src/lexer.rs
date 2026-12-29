//! SQL lexer (spec/m1.md section 4.1 and spec/m3.md section 2).

use crate::{fail, Result};

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Tok {
    Eof,
    Ident,
    Int,
    Comma,
    LParen,
    RParen,
    Star,
    Semi,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Minus,
    Dot,
    Select,
    From,
    Where,
    And,
    Group,
    By,
    Order,
    Asc,
    Sum,
    Count,
    Desc,
    Join,
    On,
    Limit,
    Insert,
    Into,
    Values,
    Update,
    Set,
    Begin,
    Commit,
    Rollback,
    Explain,
}

#[derive(Clone, Copy, Debug)]
pub struct Token {
    pub kind: Tok,
    pub off: usize,
    pub len: usize,
    pub mag: u64,
}

fn keyword(word: &[u8]) -> Tok {
    const KEYWORDS: [(&str, Tok); 23] = [
        ("select", Tok::Select),
        ("from", Tok::From),
        ("where", Tok::Where),
        ("and", Tok::And),
        ("group", Tok::Group),
        ("by", Tok::By),
        ("order", Tok::Order),
        ("asc", Tok::Asc),
        ("sum", Tok::Sum),
        ("count", Tok::Count),
        ("desc", Tok::Desc),
        ("join", Tok::Join),
        ("on", Tok::On),
        ("limit", Tok::Limit),
        ("insert", Tok::Insert),
        ("into", Tok::Into),
        ("values", Tok::Values),
        ("update", Tok::Update),
        ("set", Tok::Set),
        ("begin", Tok::Begin),
        ("commit", Tok::Commit),
        ("rollback", Tok::Rollback),
        ("explain", Tok::Explain),
    ];
    for (k, t) in KEYWORDS {
        if word.eq_ignore_ascii_case(k.as_bytes()) {
            return t;
        }
    }
    Tok::Ident
}

fn is_alpha(c: u8) -> bool {
    c.is_ascii_alphabetic() || c == b'_'
}

pub fn lex(sql: &str) -> Result<Vec<Token>> {
    let s = sql.as_bytes();
    let mut toks = Vec::new();
    let mut i = 0;
    loop {
        while i < s.len() && matches!(s[i], b' ' | b'\t' | b'\r' | b'\n') {
            i += 1;
        }
        let mut t = Token { kind: Tok::Eof, off: i, len: 0, mag: 0 };
        if i == s.len() {
            toks.push(t);
            return Ok(toks);
        }
        let c = s[i];
        if is_alpha(c) {
            while i < s.len() && (is_alpha(s[i]) || s[i].is_ascii_digit()) {
                i += 1;
            }
            t.kind = keyword(&s[t.off..i]);
        } else if c.is_ascii_digit() {
            let mut over = false;
            while i < s.len() && s[i].is_ascii_digit() {
                let dig = (s[i] - b'0') as u64;
                if t.mag > (i64::MAX as u64 + 1 - dig) / 10 {
                    over = true;
                }
                if !over {
                    t.mag = t.mag * 10 + dig;
                }
                i += 1;
            }
            if over {
                return Err(fail(1, format!("range at {}: integer literal too large", t.off)));
            }
            t.kind = Tok::Int;
        } else {
            i += 1;
            let next = s.get(i).copied();
            t.kind = match c {
                b',' => Tok::Comma,
                b'(' => Tok::LParen,
                b')' => Tok::RParen,
                b'*' => Tok::Star,
                b';' => Tok::Semi,
                b'=' => Tok::Eq,
                b'-' => Tok::Minus,
                b'.' => Tok::Dot,
                b'!' if next == Some(b'=') => {
                    i += 1;
                    Tok::Ne
                }
                b'<' if next == Some(b'=') => {
                    i += 1;
                    Tok::Le
                }
                b'<' if next == Some(b'>') => {
                    i += 1;
                    Tok::Ne
                }
                b'<' => Tok::Lt,
                b'>' if next == Some(b'=') => {
                    i += 1;
                    Tok::Ge
                }
                b'>' => Tok::Gt,
                _ => return Err(fail(1, format!("lex at {}: unexpected character", t.off))),
            };
        }
        t.len = i - t.off;
        toks.push(t);
    }
}
