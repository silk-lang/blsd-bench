//! sed [-n] SCRIPT [FILE] (spec/full.md 7)

use crate::shared::regex::{Captures, Regex};
use crate::shared::{diag, lines, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

/// The script does not parse.
struct ScriptError;

enum Addr {
    Line(u64),
    Last,
    Re(Regex),
}

enum Part {
    Lit(Vec<u8>),
    Group(usize),
}

struct Subst {
    re: Regex,
    repl: Vec<Part>,
    global: bool,
    print: bool,
    nth: u64,
}

enum Cmd {
    Print,
    Delete,
    Quit,
    LineNo,
    S(Subst),
}

struct Command {
    a1: Option<Addr>,
    a2: Option<Addr>,
    neg: bool,
    cmd: Cmd,
    active: bool,
}

struct Parser<'a> {
    s: &'a [u8],
    i: usize,
}

impl Parser<'_> {
    fn at(&self) -> Option<u8> {
        self.s.get(self.i).copied()
    }

    fn blanks(&mut self) {
        while matches!(self.at(), Some(b' ' | b'\t')) {
            self.i += 1;
        }
    }

    fn digits(&mut self) -> Result<u64, ScriptError> {
        let start = self.i;
        while self.at().is_some_and(|c| c.is_ascii_digit()) {
            self.i += 1;
        }
        if self.i - start > 18 {
            return Err(ScriptError);
        }
        Ok(self.s[start..self.i].iter().fold(0, |v, &d| v * 10 + u64::from(d - b'0')))
    }

    /// The raw text up to the next unescaped `d` (which is consumed).
    fn delimited(&mut self, d: u8) -> Result<&[u8], ScriptError> {
        let start = self.i;
        loop {
            match self.at() {
                None | Some(b'\n') => return Err(ScriptError),
                Some(b'\\') => {
                    if matches!(self.s.get(self.i + 1), None | Some(b'\n')) {
                        return Err(ScriptError);
                    }
                    self.i += 2;
                }
                Some(c) if c == d => {
                    self.i += 1;
                    return Ok(&self.s[start..self.i - 1]);
                }
                Some(_) => self.i += 1,
            }
        }
    }

    fn addr(&mut self) -> Result<Option<Addr>, ScriptError> {
        Ok(match self.at() {
            Some(c) if c.is_ascii_digit() => Some(Addr::Line(self.digits()?)),
            Some(b'$') => {
                self.i += 1;
                Some(Addr::Last)
            }
            Some(b'/') => {
                self.i += 1;
                let body = self.delimited(b'/')?;
                Some(Addr::Re(Regex::new(body, b'/').map_err(|_| ScriptError)?))
            }
            _ => None,
        })
    }

    fn subst(&mut self) -> Result<Cmd, ScriptError> {
        let d = match self.at() {
            None | Some(b'\\' | b'\n') => return Err(ScriptError),
            Some(d) => d,
        };
        self.i += 1;
        let body = self.delimited(d)?.to_vec();
        let rbody = self.delimited(d)?.to_vec();
        let re = Regex::new(&body, d).map_err(|_| ScriptError)?;
        let repl = parse_repl(&rbody, d, re.groups())?;
        let (mut global, mut print, mut nth) = (false, false, None);
        while let Some(f) = self.at().filter(|c| !b" \t;\n".contains(c)) {
            match f {
                b'g' if !global => {
                    global = true;
                    self.i += 1;
                }
                b'p' if !print => {
                    print = true;
                    self.i += 1;
                }
                b'0'..=b'9' if nth.is_none() => {
                    let n = self.digits()?;
                    if n == 0 {
                        return Err(ScriptError);
                    }
                    nth = Some(n);
                }
                _ => return Err(ScriptError),
            }
        }
        Ok(Cmd::S(Subst { re, repl, global, print, nth: nth.unwrap_or(1) }))
    }

    fn script(&mut self) -> Result<Vec<Command>, ScriptError> {
        let mut cmds = Vec::new();
        loop {
            self.blanks();
            let Some(c) = self.at() else { break };
            if c == b';' || c == b'\n' {
                self.i += 1;
                continue;
            }
            let a1 = self.addr()?;
            let mut a2 = None;
            if a1.is_some() && self.at() == Some(b',') {
                self.i += 1;
                a2 = Some(self.addr()?.ok_or(ScriptError)?);
            }
            self.blanks();
            let mut neg = false;
            if self.at() == Some(b'!') {
                neg = true;
                self.i += 1;
                self.blanks();
            }
            let k = self.at().ok_or(ScriptError)?;
            self.i += 1;
            let cmd = match k {
                b'p' => Cmd::Print,
                b'd' => Cmd::Delete,
                b'q' => Cmd::Quit,
                b'=' => Cmd::LineNo,
                b's' => self.subst()?,
                _ => return Err(ScriptError),
            };
            self.blanks();
            if self.at().is_some_and(|c| c != b';' && c != b'\n') {
                return Err(ScriptError);
            }
            cmds.push(Command { a1, a2, neg, cmd, active: false });
        }
        Ok(cmds)
    }
}

fn parse_repl(r: &[u8], d: u8, groups: usize) -> Result<Vec<Part>, ScriptError> {
    let mut parts = Vec::new();
    let mut lit = Vec::new();
    let mut i = 0;
    while i < r.len() {
        let c = r[i];
        if c == b'\\' {
            let e = r[i + 1];
            i += 2;
            if e == d || e == b'&' || e == b'\\' {
                lit.push(e);
            } else if e == b'n' {
                lit.push(b'\n');
            } else if (b'1'..=b'9').contains(&e) {
                let k = usize::from(e - b'0');
                if k > groups {
                    return Err(ScriptError);
                }
                parts.push(Part::Lit(std::mem::take(&mut lit)));
                parts.push(Part::Group(k));
            } else {
                return Err(ScriptError);
            }
            continue;
        }
        if c == b'&' {
            parts.push(Part::Lit(std::mem::take(&mut lit)));
            parts.push(Part::Group(0));
        } else {
            lit.push(c);
        }
        i += 1;
    }
    parts.push(Part::Lit(lit));
    Ok(parts)
}

fn group<'a>(ps: &'a [u8], caps: &Captures, k: usize) -> &'a [u8] {
    match (caps[2 * k], caps[2 * k + 1]) {
        (Some(a), Some(b)) if a <= b => &ps[a..b],
        _ => b"",
    }
}

/// Applies an `s` command; None when nothing was replaced.
fn substitute(ps: &[u8], s: &Subst) -> Option<Vec<u8>> {
    let mut out = Vec::new();
    let (mut copied, mut pos, mut count) = (0, 0, 0u64);
    let mut did = false;
    while pos <= ps.len() {
        let Some(caps) = s.re.search(ps, pos) else { break };
        let (s0, e0) = (caps[0].expect("match"), caps[1].expect("match"));
        count += 1;
        if count == s.nth || (s.global && count > s.nth) {
            out.extend_from_slice(&ps[copied..s0]);
            for part in &s.repl {
                match part {
                    Part::Lit(l) => out.extend_from_slice(l),
                    Part::Group(k) => out.extend_from_slice(group(ps, &caps, *k)),
                }
            }
            copied = e0;
            did = true;
            if !s.global {
                break;
            }
        }
        pos = if e0 == s0 { e0 + 1 } else { e0 };
    }
    if !did {
        return None;
    }
    out.extend_from_slice(&ps[copied..]);
    Some(out)
}

/// Output with the owed LF of a pattern space printed without one.
struct Out {
    owed: bool,
}

impl Out {
    fn emit(&mut self, b: &[u8]) {
        if self.owed {
            stream::out_byte(b'\n');
            self.owed = false;
        }
        stream::out(b);
    }

    fn pattern(&mut self, ps: &[u8], has_nl: bool) {
        self.emit(ps);
        if has_nl {
            stream::out_byte(b'\n');
        } else {
            self.owed = true;
        }
    }
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"n")?;
    let ops = p.operands(1, 2)?;
    let mut cmds = Parser { s: &ops[0], i: 0 }.script().map_err(|_| diag::usage("invalid script", b""))?;
    let data = stream::read_input(ops.get(1).map_or(b"-", |o| o))?;
    let all: Vec<&[u8]> = lines::split(&data).collect();
    let quiet = p.has(b'n');
    let mut out = Out { owed: false };
    for (idx, line) in all.iter().enumerate() {
        let lineno = idx as u64 + 1;
        let last = idx + 1 == all.len();
        let has_nl = line.ends_with(b"\n");
        let mut ps: Vec<u8> = lines::content(line).to_vec();
        let matches = |a: &Addr, ps: &[u8], ending: bool| match a {
            Addr::Line(n) => {
                if ending {
                    lineno >= *n
                } else {
                    lineno == *n
                }
            }
            Addr::Last => last,
            Addr::Re(re) => re.is_match(ps),
        };
        let (mut stop, mut deleted) = (false, false);
        for c in cmds.iter_mut() {
            let mut sel = match (&c.a1, &c.a2) {
                (None, _) => true,
                (Some(a1), None) => matches(a1, &ps, false),
                (Some(a1), Some(a2)) => {
                    if c.active {
                        if matches(a2, &ps, true) {
                            c.active = false;
                        }
                        true
                    } else if matches(a1, &ps, false) {
                        c.active = !matches!(a2, Addr::Line(n) if *n <= lineno);
                        true
                    } else {
                        false
                    }
                }
            };
            if c.neg {
                sel = !sel;
            }
            if !sel {
                continue;
            }
            match &c.cmd {
                Cmd::Print => out.pattern(&ps, has_nl),
                Cmd::LineNo => out.emit(format!("{lineno}\n").as_bytes()),
                Cmd::Delete => {
                    deleted = true;
                    break;
                }
                Cmd::Quit => {
                    stop = true;
                    break;
                }
                Cmd::S(s) => {
                    if let Some(new) = substitute(&ps, s) {
                        ps = new;
                        if s.print {
                            out.pattern(&ps, has_nl);
                        }
                    }
                }
            }
        }
        if !deleted && !quiet {
            out.pattern(&ps, has_nl);
        }
        if stop {
            break;
        }
    }
    Ok(0)
}
