//! The basic regular expressions of sed (spec/full.md 7), implemented
//! here: a backtracking matcher over a flat node list. A starred node
//! tries its longest repetition first; the first successful path wins and
//! the leftmost starting position is reported.

/// An RE that does not compile.
#[derive(Debug)]
pub struct Invalid;

enum Node {
    Lit(u8),
    Any,
    Set(Box<[bool; 256]>),
    Bol,
    Eol,
    Open(usize),
    Close(usize),
    Ref(usize),
    Star(Box<Node>),
}

pub struct Regex {
    nodes: Vec<Node>,
    groups: usize,
}

/// Capture slots: 2k and 2k+1 hold the start and end of group k (group 0
/// is the whole match).
pub type Captures = Vec<Option<usize>>;

/// Bytes that stand for themselves after a backslash.
const SPECIAL_ESC: &[u8] = b".*[]\\^$/";

impl Node {
    fn one(&self, b: u8) -> bool {
        match self {
            Node::Lit(c) => *c == b,
            Node::Any => true,
            Node::Set(t) => t[usize::from(b)],
            _ => false,
        }
    }
}

impl Regex {
    /// Compiles `rx`, in which `\` followed by `delim` stands for `delim`.
    pub fn new(rx: &[u8], delim: u8) -> Result<Regex, Invalid> {
        if rx.is_empty() {
            return Err(Invalid);
        }
        let n = rx.len();
        let mut nodes: Vec<Node> = Vec::new();
        let mut stack = Vec::new();
        let mut closed = [false; 10];
        let mut groups = 0;
        let mut i = 0;
        while i < n {
            let c = rx[i];
            if c == b'^' && i == 0 {
                nodes.push(Node::Bol);
                i += 1;
                continue;
            }
            if c == b'$' && i == n - 1 {
                nodes.push(Node::Eol);
                i += 1;
                continue;
            }
            if c == b'*' {
                match nodes.last() {
                    Some(Node::Close(_)) => return Err(Invalid),
                    Some(Node::Lit(_) | Node::Any | Node::Set(_) | Node::Ref(_)) => {
                        let prev = nodes.pop().expect("last");
                        nodes.push(Node::Star(Box::new(prev)));
                    }
                    _ => nodes.push(Node::Lit(c)),
                }
                i += 1;
                continue;
            }
            if c == b'\\' {
                let &d = rx.get(i + 1).ok_or(Invalid)?;
                i += 2;
                if d == delim {
                    nodes.push(Node::Lit(d));
                } else if d == b'(' {
                    groups += 1;
                    stack.push(groups);
                    nodes.push(Node::Open(groups));
                } else if d == b')' {
                    let k = stack.pop().ok_or(Invalid)?;
                    if k < closed.len() {
                        closed[k] = true;
                    }
                    nodes.push(Node::Close(k));
                } else if (b'1'..=b'9').contains(&d) {
                    let k = usize::from(d - b'0');
                    if !closed[k] {
                        return Err(Invalid);
                    }
                    nodes.push(Node::Ref(k));
                } else if SPECIAL_ESC.contains(&d) {
                    nodes.push(Node::Lit(d));
                } else {
                    return Err(Invalid);
                }
                continue;
            }
            if c == b'[' {
                i += 1;
                let neg = rx.get(i) == Some(&b'^');
                if neg {
                    i += 1;
                }
                let mut members = [false; 256];
                let mut first = true;
                loop {
                    let &(mut b) = rx.get(i).ok_or(Invalid)?;
                    if b == b']' && !first {
                        i += 1;
                        break;
                    }
                    first = false;
                    if b == b'\\' && rx.get(i + 1) == Some(&delim) {
                        b = delim;
                        i += 1;
                    }
                    if i + 2 < n && rx[i + 1] == b'-' && rx[i + 2] != b']' {
                        let mut e = rx[i + 2];
                        let mut step = 3;
                        if e == b'\\' && rx.get(i + 3) == Some(&delim) {
                            e = delim;
                            step = 4;
                        }
                        if e < b {
                            return Err(Invalid);
                        }
                        members[usize::from(b)..=usize::from(e)].fill(true);
                        i += step;
                    } else {
                        members[usize::from(b)] = true;
                        i += 1;
                    }
                }
                if neg {
                    members.iter_mut().for_each(|m| *m = !*m);
                }
                nodes.push(Node::Set(Box::new(members)));
                continue;
            }
            nodes.push(if c == b'.' { Node::Any } else { Node::Lit(c) });
            i += 1;
        }
        if !stack.is_empty() {
            return Err(Invalid);
        }
        Ok(Regex { nodes, groups })
    }

    /// Number of groups.
    pub fn groups(&self) -> usize {
        self.groups
    }

    /// The first match starting at or after `pos`.
    pub fn search(&self, s: &[u8], pos: usize) -> Option<Captures> {
        let mut caps = vec![None; 2 * (self.groups + 1)];
        for start in pos..=s.len() {
            if let Some(end) = self.at(0, s, start, &mut caps) {
                caps[0] = Some(start);
                caps[1] = Some(end);
                return Some(caps);
            }
        }
        None
    }

    pub fn is_match(&self, s: &[u8]) -> bool {
        self.search(s, 0).is_some()
    }

    fn group<'a>(s: &'a [u8], caps: &Captures, k: usize) -> &'a [u8] {
        let a = caps[2 * k].unwrap_or(0);
        let b = caps[2 * k + 1].unwrap_or(s.len());
        s.get(a..b).unwrap_or(&[])
    }

    fn at(&self, i: usize, s: &[u8], pos: usize, caps: &mut Captures) -> Option<usize> {
        let Some(node) = self.nodes.get(i) else { return Some(pos) };
        match node {
            Node::Lit(_) | Node::Any | Node::Set(_) => {
                if pos < s.len() && node.one(s[pos]) {
                    self.at(i + 1, s, pos + 1, caps)
                } else {
                    None
                }
            }
            Node::Bol | Node::Eol => {
                let ok = if matches!(node, Node::Bol) { pos == 0 } else { pos == s.len() };
                if ok {
                    self.at(i + 1, s, pos, caps)
                } else {
                    None
                }
            }
            Node::Open(k) | Node::Close(k) => {
                let slot = 2 * k + usize::from(matches!(node, Node::Close(_)));
                let old = caps[slot];
                caps[slot] = Some(pos);
                let r = self.at(i + 1, s, pos, caps);
                if r.is_none() {
                    caps[slot] = old;
                }
                r
            }
            Node::Ref(k) => {
                let t = Self::group(s, caps, *k);
                if s[pos..].starts_with(t) {
                    self.at(i + 1, s, pos + t.len(), caps)
                } else {
                    None
                }
            }
            Node::Star(inner) => {
                if let Node::Ref(k) = **inner {
                    let t = Self::group(s, caps, k).to_vec();
                    if t.is_empty() {
                        return self.at(i + 1, s, pos, caps);
                    }
                    let mut ends = vec![pos];
                    while s[*ends.last().expect("nonempty")..].starts_with(&t) {
                        let e = ends.last().expect("nonempty") + t.len();
                        ends.push(e);
                    }
                    ends.iter().rev().find_map(|&e| self.at(i + 1, s, e, caps))
                } else {
                    let mut e = pos;
                    while e < s.len() && inner.one(s[e]) {
                        e += 1;
                    }
                    (pos..=e).rev().find_map(|e| self.at(i + 1, s, e, caps))
                }
            }
        }
    }
}
