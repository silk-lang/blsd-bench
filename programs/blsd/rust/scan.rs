use super::*;
use std::{
    cmp::Ordering as O,
    collections::{HashMap, HashSet},
    os::fd::AsRawFd,
    os::unix::fs::{MetadataExt, OpenOptionsExt},
};
// x86_64 Linux glibc stat and timespec.
#[repr(C)]
#[derive(Default, Copy, Clone)]
struct Stamp {
    sec: i64,
    ns: i64,
}
#[repr(C)]
#[derive(Default)]
struct Stat {
    dev: u64,
    ino: u64,
    links: u64,
    mode: u32,
    uid: u32,
    gid: u32,
    pad: u32,
    device: u64,
    size: u64,
    block: u64,
    blocks: u64,
    at: Stamp,
    mt: Stamp,
    ct: Stamp,
    res: [i64; 3],
}
extern "C" {
    fn fstatat(fd: i32, n: *const i8, s: *mut Stat, flags: i32) -> i32;
    fn getdents64(fd: i32, p: *mut u8, n: usize) -> isize;
    fn readlinkat(fd: i32, n: *const i8, b: *mut u8, size: usize) -> isize;
    fn llistxattr(p: *const u8, b: *mut u8, n: usize) -> isize;
    fn fnmatch(p: *const i8, n: *const i8, f: i32) -> i32;
    fn strerror(e: i32) -> *const i8;
}
fn glob(p: &str, n: &str) -> bool {
    let (Ok(a), Ok(b)) = (CString::new(p), CString::new(n)) else {
        return false;
    };
    unsafe { fnmatch(a.as_ptr(), b.as_ptr(), 1) == 0 }
}
pub fn child(p: &str, n: &str) -> String {
    if p.is_empty() || n.starts_with('/') {
        n.into()
    } else if p.ends_with('/') {
        format!("{p}{n}")
    } else {
        format!("{p}/{n}")
    }
}
fn reason(e: io::Error) -> String {
    unsafe {
        CStr::from_ptr(strerror(e.raw_os_error().unwrap_or(5)))
            .to_string_lossy()
            .into_owned()
    }
}
fn total_size(path: &str) -> u64 {
    let mut todo = vec![path.to_owned()];
    let mut sum = 0u64;
    let mut ids = HashSet::new();
    let mut buf = vec![0; 65536];
    while let Some(p) = todo.pop() {
        let Ok(dir) = fs::OpenOptions::new()
            .read(true)
            .custom_flags(if p == path { 65536 } else { 196608 })
            .open(&p)
        else {
            continue;
        };
        let Ok(m) = dir.metadata() else { continue };
        if !ids.insert((m.dev(), m.ino())) {
            continue;
        }
        let fd = dir.as_raw_fd();
        let _ = entries(fd, &mut buf, |n, _| {
            let mut st = Stat::default();
            if unsafe { fstatat(fd, n.as_ptr(), &mut st, 256) } != 0 {
                return;
            }
            match st.mode >> 12 {
                4 => todo.push(child(&p, &n.to_string_lossy())),
                8 if st.links == 1 || ids.insert((st.dev, st.ino)) => (),
                _ => return,
            }
            sum = sum.saturating_add(st.size);
        });
    }
    sum
}
fn entries(fd: i32, buf: &mut [u8], mut f: impl FnMut(&CStr, u8)) -> io::Result<()> {
    loop {
        let len = unsafe { getdents64(fd, buf.as_mut_ptr(), buf.len()) };
        if len < 0 {
            return Err(io::Error::last_os_error());
        }
        if len == 0 {
            return Ok(());
        }
        let mut data = &buf[..len as usize];
        while !data.is_empty() {
            let size = u16::from_ne_bytes([data[16], data[17]]) as usize;
            let n = CStr::from_bytes_until_nul(&data[19..size]).unwrap();
            if !matches!(n.to_bytes(), b"." | b"..") {
                f(n, data[18])
            }
            data = &data[size..]
        }
    }
}
#[derive(Default, Clone, Copy)]
pub struct Entry {
    pub start: u32,
    pub end: u32,
    pub mode: u16,
    pub kind: u8,
    pub git: u8,
    pub marker: bool,
    pub broken: bool,
    pub links_dir: bool,
    pub failed: bool,
}
#[derive(Clone, Copy)]
pub struct Meta {
    pub size: u64,
    pub uid: u32,
    pub gid: u32,
    pub sec: i64,
    pub nano: u32,
    pub links: u32,
}
#[derive(Default)]
pub struct Batch {
    pub names: String,
    pub rows: Vec<Entry>,
    pub data: Vec<Meta>,
    pub inodes: Vec<u64>,
    pub allocated: Vec<u64>,
    pub targets: HashMap<usize, String>,
}
impl Batch {
    pub fn name(&self, i: usize) -> &str {
        let r = self.rows[i];
        &self.names[r.start as usize..r.end as usize]
    }
    pub fn append(&mut self, mut r: Entry, n: &str) {
        if self.names.len() + n.len() > u32::MAX as usize {
            process::exit(2)
        }
        r.start = self.names.len() as u32;
        self.names.push_str(n);
        r.end = self.names.len() as u32;
        self.rows.push(r)
    }
    pub fn order(&self, o: &Options) -> Vec<u32> {
        let mut v: Vec<_> = (0..self.rows.len() as u32).collect();
        if o.sort != "none" {
            v.sort_unstable_by(|&i, &j| compare(self, o, i as usize, j as usize))
        }
        v
    }
}
struct Need {
    stat: bool,
    meta: bool,
    inode: bool,
    alloc: bool,
    xattr: bool,
    target: bool,
    follow: bool,
    git: bool,
}
fn requirements(o: &Options) -> Need {
    let col = |k| has(&o.blocks, k);
    let inode = o.json || col("inode");
    let alloc = col("allocated_size");
    let meta = o.json
        || matches!(o.sort.as_str(), "size" | "time")
        || ["user", "group", "links", "size", "size_value", "date"]
            .into_iter()
            .any(col);
    let style = o.color == "always" || o.icon == "always";
    Need {
        meta,
        inode,
        alloc,
        stat: meta
            || inode
            || alloc
            || col("permission")
            || style
            || o.indicator == "classify"
            || o.follow == "all",
        xattr: !o.noattr && !o.json && o.layout != "grid" && col("permission"),
        target: !o.nolink && o.layout != "grid" && (o.json || col("name")),
        follow: style || o.dirs || o.group != "none" || o.follow == "all",
        git: o.git || o.sort == "git" || col("git"),
    }
}
pub struct Rule {
    base: String,
    pattern: String,
    neg: bool,
    dir: bool,
    anchor: bool,
}
pub struct Scan {
    need: Need,
    buf: Vec<u8>,
    path: Vec<u8>,
    pub code: i32,
    pub rules: Vec<Rule>,
    states: HashMap<String, u8>,
}
fn rank(c: u8) -> u8 {
    match c {
        b'!' => 2,
        b'?' => 4,
        b'A' => 3,
        b'T' => 5,
        b'R' | b'C' => 7,
        b'D' => 6,
        b'M' => 8,
        b'U' => 9,
        _ => 1,
    }
}
impl Scan {
    pub fn new(o: &mut Options) -> Self {
        let mut s = Self {
            need: requirements(o),
            buf: vec![],
            path: vec![],
            code: 0,
            rules: vec![],
            states: HashMap::new(),
        };
        if s.need.git {
            let mut found = false;
            for path in &o.paths {
                let Ok(out) = process::Command::new("git")
                    .args([
                        "-C",
                        path,
                        "--no-optional-locks",
                        "-c",
                        "core.quotepath=false",
                        "status",
                        "--porcelain=v2",
                        "-z",
                        "--untracked-files=all",
                        "--ignored=matching",
                        "--",
                        ".",
                    ])
                    .output()
                else {
                    continue;
                };
                if !out.status.success() {
                    continue;
                }
                found = true;
                let mut it = out.stdout.split(|x| *x == 0);
                while let Some(v) = it.next() {
                    if v.len() < 2 {
                        continue;
                    }
                    let count = match v[0] {
                        b'1' => 8,
                        b'2' => 9,
                        b'u' => 10,
                        _ => 1,
                    };
                    let code = if v[0] == b'u' {
                        25
                    } else if count == 1 {
                        16 + rank(v[0])
                    } else {
                        rank(v[2]) * 16 + rank(v[3])
                    };
                    if let Some(rel) = v.splitn(count + 1, |x| *x == 32).nth(count) {
                        let mut p = child(path, String::from_utf8_lossy(rel).trim_end_matches('/'));
                        while p.len() > path.len() {
                            let old = s.states.entry(p.clone()).or_default();
                            *old = (*old & 240).max(code & 240) | (*old & 15).max(code & 15);
                            let Some(i) = p.rfind('/') else { break };
                            p.truncate(i)
                        }
                    }
                    if v[0] == b'2' {
                        it.next();
                    }
                }
            }
            if !found && o.blocks.len() > 1 {
                o.blocks.retain(|k| k != "git")
            }
        }
        s
    }
    pub fn issue(&mut self, code: i32, path: &str, reason: &str) {
        eprintln!("blsd: {}: {reason}", safe(path));
        self.code = self.code.max(code)
    }
    pub fn args(&mut self, o: &Options) -> Batch {
        let mut b = Batch::default();
        for p in &o.paths {
            let n = CString::new(p.as_str()).unwrap();
            self.collect(&mut b, o, -100, ".", &n, 0, true)
        }
        b
    }
    pub fn dir(&mut self, o: &Options, path: &str, ids: &mut Vec<(u64, u64)>) -> io::Result<Batch> {
        let dir = fs::OpenOptions::new()
            .read(true)
            .custom_flags(65536)
            .open(path)?;
        let fd = dir.as_raw_fd();
        let mut b = Batch::default();
        if o.follow == "all" {
            let st = dir.metadata()?;
            let id = (st.dev(), st.ino());
            if ids.contains(&id) {
                self.issue(1, path, "Symbolic link loop detected");
                return Ok(b);
            }
            ids.push(id)
        }
        if o.gitignore {
            if let Ok(text) = fs::read_to_string(child(path, ".gitignore")) {
                for line in text.lines() {
                    let a = line.trim();
                    if a.is_empty() || a.starts_with('#') {
                        continue;
                    }
                    let pattern = a.trim_start_matches('!').trim_end_matches('/');
                    self.rules.push(Rule {
                        base: child(path, ""),
                        neg: a.starts_with('!'),
                        dir: a.ends_with('/'),
                        anchor: pattern.contains('/'),
                        pattern: pattern.trim_start_matches('/').into(),
                    })
                }
            }
        }
        if o.show == "all" && o.layout != "tree" && !o.dirs {
            for n in [c".", c".."] {
                self.collect(&mut b, o, fd, path, n, 0, false)
            }
        }
        let mut buf = mem::take(&mut self.buf);
        buf.resize(65536, 0);
        let res = entries(fd, &mut buf, |n, kind| {
            self.collect(&mut b, o, fd, path, n, kind, false)
        });
        self.buf = buf;
        res?;
        Ok(b)
    }
    pub fn error(&mut self, code: i32, path: &str, e: io::Error) {
        self.issue(code, path, &reason(e))
    }
    fn collect(
        &mut self,
        b: &mut Batch,
        o: &Options,
        fd: i32,
        parent: &str,
        raw: &CStr,
        kind: u8,
        arg: bool,
    ) {
        let n = raw.to_string_lossy();
        let n = &*n;
        if !arg
            && (n.starts_with('.') && (o.show == "visible-only" || o.dirs)
                || o.ignores.iter().any(|p| glob(p, n)))
        {
            return;
        }
        let mut r = Entry {
            kind,
            ..Default::default()
        };
        let mut st = Stat::default();
        if arg || self.need.stat || kind == 0 {
            if unsafe { fstatat(fd, raw.as_ptr(), &mut st, 256) } != 0 {
                let e = io::Error::last_os_error();
                self.error(if arg { 2 } else { 1 }, &child(parent, n), e);
                return;
            }
            r.mode = st.mode as u16;
            r.kind = (st.mode >> 12) as u8
        }
        if r.kind == 10 {
            let follow = o.follow == "all" || arg && o.follow == "args";
            if follow || self.need.follow {
                let mut dest = Stat::default();
                if unsafe { fstatat(fd, raw.as_ptr(), &mut dest, 0) } == 0 {
                    r.links_dir = dest.mode >> 12 == 4;
                    if follow {
                        st = dest;
                        r.mode = st.mode as u16;
                        r.kind = (st.mode >> 12) as u8
                    }
                } else {
                    r.broken = true;
                    r.failed = follow;
                    if follow {
                        let e = io::Error::last_os_error();
                        self.error(1, &child(parent, n), e)
                    }
                }
            }
        }
        if !arg
            && o.layout == "tree"
            && r.kind != 4
            && (o.dirs || !o.filters.is_empty() && !o.filters.iter().any(|p| glob(p, n)))
        {
            return;
        }
        if o.gitignore || self.need.git {
            let path = child(parent, n);
            let mut hide = false;
            if o.gitignore && !arg {
                for rule in &self.rules {
                    if rule.dir && r.kind != 4 {
                        continue;
                    }
                    if let Some(rel) = path.strip_prefix(&rule.base) {
                        if glob(&rule.pattern, if rule.anchor { rel } else { n }) {
                            hide = !rule.neg
                        }
                    }
                }
            }
            if hide {
                return;
            }
            r.git = *self.states.get(&path).unwrap_or(&0)
        }
        if self.need.target && r.kind == 10 && !r.failed {
            let mut a = [0; 4096];
            let len = unsafe { readlinkat(fd, raw.as_ptr(), a.as_mut_ptr(), a.len()) };
            if len >= 0 {
                b.targets.insert(
                    b.rows.len(),
                    String::from_utf8_lossy(&a[..len as usize]).into_owned(),
                );
            }
        }
        if self.need.xattr && !r.failed {
            self.path.clear();
            if !arg {
                self.path.extend_from_slice(parent.as_bytes());
                if !parent.ends_with('/') {
                    self.path.push(47)
                }
            }
            self.path.extend_from_slice(raw.to_bytes_with_nul());
            r.marker = unsafe { llistxattr(self.path.as_ptr(), std::ptr::null_mut(), 0) } > 0
        }
        if self.need.meta {
            let tm = match o.field.as_str() {
                "atime" => st.at,
                "ctime" => st.ct,
                "btime" => Stamp {
                    sec: i64::MIN,
                    ns: 0,
                },
                _ => st.mt,
            };
            let mut size = if matches!(r.kind, 2 | 6) {
                st.device
            } else {
                st.size
            };
            if o.total
                && r.kind == 4
                && (!arg && !matches!(n, "." | "..") || arg && (o.dirs || o.layout == "tree"))
            {
                size = size.saturating_add(total_size(&child(parent, n)))
            }
            b.data.push(Meta {
                size,
                uid: st.uid,
                gid: st.gid,
                sec: tm.sec,
                nano: tm.ns as u32,
                links: st.links as u32,
            })
        }
        if self.need.inode {
            b.inodes.push(st.ino)
        }
        if self.need.alloc {
            b.allocated.push(st.blocks * 512)
        }
        b.append(r, n)
    }
}
pub fn extension(s: &str) -> &str {
    match s.rfind('.') {
        Some(i) if i > 0 => &s[i + 1..],
        _ => "",
    }
}
pub fn folded(a: &str, b: &str) -> O {
    let (mut i, mut j) = (0, 0);
    while i < a.len() && j < b.len() {
        let x = a.as_bytes()[i];
        let y = b.as_bytes()[j];
        let cmp = if x < 128 && y < 128 {
            i += 1;
            j += 1;
            x.to_ascii_lowercase().cmp(&y.to_ascii_lowercase())
        } else {
            let u = a[i..].chars().next().unwrap();
            let v = b[j..].chars().next().unwrap();
            i += u.len_utf8();
            j += v.len_utf8();
            u.to_lowercase().next().cmp(&v.to_lowercase().next())
        };
        if !cmp.is_eq() {
            return cmp;
        }
    }
    (a.len() - i).cmp(&(b.len() - j))
}
fn digit(c: u8) -> bool {
    c.is_ascii_digit()
}
fn part(a: &[u8], b: &[u8]) -> O {
    fn weight(x: Option<&u8>) -> i32 {
        match x {
            None => -1,
            Some(b'~') => -2,
            Some(&v) if digit(v) => 0,
            Some(&v) if v.is_ascii_alphabetic() => v as i32,
            Some(&v) => v as i32 + 256,
        }
    }
    let (mut i, mut j) = (0, 0);
    while i < a.len() || j < b.len() {
        while i < a.len() && !digit(a[i]) || j < b.len() && !digit(b[j]) {
            let d = weight(a.get(i)).cmp(&weight(b.get(j)));
            if !d.is_eq() {
                return d;
            }
            i += 1;
            j += 1
        }
        while a.get(i) == Some(&48) {
            i += 1
        }
        while b.get(j) == Some(&48) {
            j += 1
        }
        let mut first = O::Equal;
        while i < a.len() && j < b.len() && digit(a[i]) && digit(b[j]) {
            first = first.then(a[i].cmp(&b[j]));
            i += 1;
            j += 1
        }
        if i < a.len() && digit(a[i]) {
            return O::Greater;
        }
        if j < b.len() && digit(b[j]) {
            return O::Less;
        }
        if !first.is_eq() {
            return first;
        }
    }
    O::Equal
}
fn stem(s: &[u8]) -> &[u8] {
    let mut end = s.len();
    while end > 1 {
        let mut i = end;
        while i > 1 && (s[i - 1].is_ascii_alphanumeric() || s[i - 1] == 126) {
            i -= 1
        }
        if i == end || i < 2 || s[i - 1] != 46 || digit(s[i]) {
            break;
        }
        end = i - 1
    }
    &s[..end]
}
fn dot(s: &str) -> i32 {
    match s {
        "." => 0,
        ".." => 1,
        _ if s.starts_with('.') => 2,
        _ => 3,
    }
}
fn compare(b: &Batch, o: &Options, i: usize, j: usize) -> O {
    if o.group != "none" {
        let dir = |r: Entry| r.kind == 4 || r.links_dir;
        let (x, y) = (dir(b.rows[i]), dir(b.rows[j]));
        if x != y {
            return if x == (o.group == "first") {
                O::Less
            } else {
                O::Greater
            };
        }
    }
    let (a, z) = (b.name(i), b.name(j));
    let c = match o.sort.as_str() {
        "size" => b.data[j].size.cmp(&b.data[i].size),
        "time" => {
            let (x, y) = (b.data[i], b.data[j]);
            (y.sec, y.nano).cmp(&(x.sec, x.nano))
        }
        "git" => b.rows[i].git.cmp(&b.rows[j].git),
        "Name" => a.cmp(z),
        "extension" | "Extension" => {
            let (x, y) = (extension(a), extension(z));
            let trailing = |n: &str| n.ends_with('.') && n.len() > 1 && n != "..";
            if x.is_empty() && y.is_empty() {
                trailing(a).cmp(&trailing(z))
            } else if o.sort == "extension" {
                folded(x, y)
            } else {
                x.cmp(y)
            }
        }
        "version" => dot(a)
            .cmp(&dot(z))
            .then_with(|| part(stem(a.as_bytes()), stem(z.as_bytes())))
            .then_with(|| part(a.as_bytes(), z.as_bytes())),
        _ => O::Equal,
    }
    .then_with(|| folded(a, z))
    .then_with(|| a.cmp(z));
    if o.reverse {
        c.reverse()
    } else {
        c
    }
}
