use super::*;
use std::{
    collections::HashMap,
    time::{SystemTime, UNIX_EPOCH},
};
use tables::*;
const RESET: &str = "\x1b[0m";
fn control(c: char) -> bool {
    matches!(c as u32,0..=31|127..=159|0x202a..=0x202e|0x2066..=0x2069|0x200b|0x200e|0x200f|0xfeff)
}
pub fn safe(n: &str) -> String {
    let mut b = String::new();
    escape(&mut b, n, true, false);
    b
}
fn escape(b: &mut String, n: &str, literal: bool, json: bool) {
    let mut quote = n.starts_with(['#', '~']) || matches!(n, "{" | "}");
    let (mut apostrophe, mut simple, mut dirty) = (false, true, false);
    for (i, c) in n.char_indices() {
        match c {
            _ if control(c) => {
                dirty = true;
                quote = true;
                simple = false
            }
            '\'' => {
                apostrophe = true;
                quote = true
            }
            ' ' => quote = true,
            '!' | '"' | '$' | '&' | '(' | ')' | '*' | ';' | '<' | '=' | '>' | '?' | '[' | '\\'
            | '^' | '\x60' | '|' => {
                quote = true;
                simple = false
            }
            '#' | '~' if i > 0 => simple = false,
            '{' | '}' => simple = false,
            _ => (),
        }
    }
    quote &= !literal;
    if !dirty && !quote && !json {
        b.push_str(n);
        return;
    }
    let delim = if apostrophe && simple || json {
        '"'
    } else {
        '\''
    };
    if quote || json {
        b.push(delim)
    }
    for c in n.chars() {
        match c {
            '\n' => b.push_str("\\n"),
            '\t' => b.push_str("\\t"),
            '\r' => b.push_str("\\r"),
            '"' | '\\' if json => {
                b.push('\\');
                b.push(c)
            }
            _ if json && c < ' ' => write!(b, "\\u{:04x}", c as u32).unwrap(),
            _ if !json && control(c) => write!(b, "\\u{{{:x}}}", c as u32).unwrap(),
            '\'' if quote && delim == '\'' => b.push_str("'\\''"),
            _ => b.push(c),
        }
    }
    if quote || json {
        b.push(delim)
    }
}
fn width(n: &str) -> usize {
    let mut it = n.chars();
    let (mut w, mut prev, mut join) = (0, 0, false);
    while let Some(x) = it.next() {
        let c = x as u32;
        if c == 27 {
            let osc = it.next() == Some(']');
            while let Some(ch) = it.next() {
                if !osc && ('@'..='~').contains(&ch)
                    || osc && ch == '\x1b' && it.next() == Some('\\')
                {
                    break;
                }
            }
        } else if c < 128 {
            if c >= 32 {
                w += 1
            }
            prev = 1
        } else if c == 65039 && prev == 1 {
            w += 1;
            prev = 2
        } else if c == 8205 {
            join = true
        } else if !matches!(c,768..=879|65024..=65039|127995..=127999) {
            prev = if matches!(c,0x1100..=0x115f|0x2e80..=0xa4cf|0xac00..=0xd7a3|0xf900..=0xfaff|0xfe10..=0xfe6f|0xff01..=0xff60|0x1f300..=0x1faff|0x20000..=0x3fffd)
            {
                2
            } else {
                1
            };
            if !join {
                w += prev
            }
            join = false
        }
    }
    w
}
fn uri(b: &mut String, n: &str) {
    for c in n.bytes() {
        if c.is_ascii_alphanumeric() || b"/-_.~".contains(&c) {
            b.push(c as char)
        } else {
            write!(b, "%{c:02X}").unwrap()
        }
    }
}
fn size(b: &mut String, n: u64, mode: &str, sep: bool, value: bool) {
    let base = if mode == "si" { 1000 } else { 1024 };
    if mode == "bytes" || n < base {
        if sep && n >= 1000 {
            let s = n.to_string();
            for (i, c) in s.char_indices() {
                if i > 0 && (s.len() - i) % 3 == 0 {
                    b.push(',')
                }
                b.push(c)
            }
        } else {
            write!(b, "{n}").unwrap()
        }
        if mode != "bytes" && !value {
            b.push_str(if mode == "short" { "B" } else { " B" })
        }
        return;
    }
    let (mut unit, mut k) = (base, 0);
    while k < 3 && n > unit * (base - 1) {
        unit *= base;
        k += 1
    }
    let x = n / unit * 10 + (n % unit * 10 + unit / 2) / unit;
    if x < 100 {
        write!(b, "{}.{}", x / 10, x % 10).unwrap()
    } else {
        write!(b, "{}", (x + 5) / 10).unwrap()
    }
    if !value {
        if mode != "short" {
            b.push(' ')
        }
        b.push(b"KMGT"[k] as char);
        if mode == "iec" {
            b.push('i')
        }
        if mode != "short" {
            b.push('B')
        }
    }
}
fn type_id(r: Entry) -> usize {
    match r.kind {
        4 => 0,
        8 if r.mode & 73 != 0 => 4,
        8 => 1,
        1 => 2,
        12 => 3,
        10 if r.links_dir => 5,
        10 => 6,
        2 => 7,
        6 => 8,
        _ => 9,
    }
}
fn lookup(table: &'static str, n: &str) -> Option<&'static str> {
    if n.is_empty() || n.len() > 32 {
        return None;
    }
    let (mut lo, mut hi) = (0, table.len());
    while lo < hi {
        let mut mid = (lo + hi) / 2;
        while mid > lo && table.as_bytes()[mid - 1] != 10 {
            mid -= 1
        }
        let end = mid + table[mid..hi].find('\n').unwrap_or(hi - mid);
        let (k, v) = table[mid..end].split_once(' ')?;
        match folded(n, k) {
            std::cmp::Ordering::Less => hi = mid,
            std::cmp::Ordering::Greater => lo = end + 1,
            _ => return Some(v),
        }
    }
    None
}
fn icon<'a>(t: &'a Theme, r: Entry, n: &str, unicode: bool) -> &'a str {
    let id = type_id(r);
    if unicode {
        return UNICODE[id];
    }
    if !t.icons.is_empty() && matches!(r.kind, 4 | 8) {
        let prefix = if r.kind == 4 { "dir-name" } else { "name" };
        if let Some(g) = t.icons.get(&format!("{prefix}.{}", n.to_lowercase())) {
            return g;
        }
    }
    if r.kind == 4 && DIR_NAMES.iter().any(|d| folded(d, n).is_eq()) {
        if let Some(g) = lookup(FILENAMES, n) {
            return g;
        }
    }
    if r.kind == 8 {
        if let Some(g) = lookup(FILENAMES, n)
            .or_else(|| {
                if t.icons.is_empty() {
                    None
                } else {
                    t.icons
                        .get(&format!("extension.{}", extension(n).to_lowercase()))
                        .map(String::as_str)
                }
            })
            .or_else(|| lookup(EXTENSIONS, extension(n)))
        {
            return g;
        }
        if n.get(..3).is_some_and(|p| p.eq_ignore_ascii_case("log"))
            && n.as_bytes()
                .get(3)
                .is_none_or(|x| x.is_ascii_digit() || b".-_".contains(x))
        {
            return "";
        }
    }
    if !t.icons.is_empty() {
        if let Some(g) = t.icons.get(&format!("filetype.{}", TYPES[id])) {
            return g;
        }
    }
    FANCY[id]
}
fn indicator(r: Entry, style: &str) -> &'static str {
    if style == "none" {
        return "";
    }
    if r.kind == 4 {
        return "/";
    }
    if style == "slash" {
        return "";
    }
    match r.kind {
        1 => "|",
        10 => "@",
        12 => "=",
        8 if style == "classify" && r.mode & 73 != 0 => "*",
        _ => "",
    }
}
fn paint(t: &Theme, k: &str, b: &mut String, c: u64) {
    if let Some(code) = t.colors.get(k) {
        write!(b, "\x1b[{code}m").unwrap();
        return;
    }
    write!(b, "\x1b[38;5;{c}m").unwrap()
}
fn color_code(value: &str) -> Option<String> {
    let names = [
        "black",
        "dark_red",
        "dark_green",
        "dark_yellow",
        "dark_blue",
        "dark_magenta",
        "dark_cyan",
        "grey",
        "dark_grey",
        "red",
        "green",
        "yellow",
        "blue",
        "magenta",
        "cyan",
        "white",
    ];
    if let Some(i) = names.iter().position(|&n| n == value) {
        return Some(format!("38;5;{i}"));
    }
    if let Ok(x) = value.parse::<u8>() {
        return Some(format!("38;5;{x}"));
    }
    let rgb = value
        .trim_matches(['[', ']'])
        .split(',')
        .map(|x| x.trim().parse::<u8>())
        .collect::<Result<Vec<_>, _>>()
        .ok()?;
    if let [r, g, b] = &rgb[..] {
        Some(format!("38;2;{r};{g};{b}"))
    } else {
        None
    }
}
fn theme_file(name: &str, icon: bool, ls: &mut String) -> HashMap<String, String> {
    let mut map = HashMap::new();
    for (key, sub) in [("HOME", ".config/lsd"), ("XDG_CONFIG_HOME", "lsd")] {
        let base = envval(key);
        let stem = if name.starts_with('/') {
            name.into()
        } else if base.is_empty() || key.starts_with('X') && !base.starts_with('/') {
            continue;
        } else {
            format!("{base}/{sub}/{name}")
        };
        for ext in ["yaml", "yml"] {
            let p = if stem.ends_with(".yaml") || stem.ends_with(".yml") {
                stem.clone()
            } else {
                format!("{stem}.{ext}")
            };
            let Ok(text) = fs::read_to_string(&p) else {
                continue;
            };
            let mut stack: Vec<(usize, &str)> = vec![];
            for line in text.lines() {
                let indent = line.len() - line.trim_start().len();
                let line = line.trim();
                if line.is_empty() || line.starts_with('#') {
                    continue;
                }
                let Some((k, v)) = line.split_once(':') else {
                    continue;
                };
                let v = v.trim();
                while stack.last().is_some_and(|x| x.0 >= indent) {
                    stack.pop();
                }
                if v.is_empty() {
                    stack.push((indent, k));
                    continue;
                }
                let key = stack
                    .iter()
                    .map(|x| x.1)
                    .chain([k])
                    .collect::<Vec<_>>()
                    .join(".");
                let v = v.trim_matches(['\'', '"']);
                if icon {
                    map.insert(key.to_lowercase(), v.to_owned());
                } else if matches!(key.as_str(), "ls_colors" | "ls-colors") {
                    *ls = v.into()
                } else if let Some(code) = color_code(v) {
                    map.insert(key, code);
                } else {
                    eprintln!(
                        "blsd: warning: cannot load custom theme {} (invalid color)",
                        safe(&p)
                    );
                    return HashMap::new();
                }
            }
            return map;
        }
    }
    if !matches!(name, "colors" | "icons") {
        eprintln!(
            "blsd: warning: cannot load custom theme {} (missing)",
            safe(name)
        )
    }
    map
}
struct Theme {
    colors: HashMap<String, String>,
    icons: HashMap<String, String>,
    pale: bool,
    ls: Vec<(String, String)>,
}
impl Theme {
    fn new(o: &mut Options) -> Self {
        let pale = envval("TERM_BACKGROUND") == "light";
        let theme = if pale { &o.light } else { &o.dark };
        let mut ls = vec![];
        let mut colors = HashMap::new();
        let icons = if !o.skip && o.icon == "always" && o.theme == "fancy" {
            theme_file("icons", true, &mut String::new())
        } else {
            HashMap::new()
        };
        if theme == "no-color" {
            o.color = "never".into()
        } else if theme != "no-lscolors" && o.color == "always" {
            let mut rules = envval("LS_COLORS");
            if !o.skip {
                colors = theme_file(
                    if theme == "default" { "colors" } else { theme },
                    false,
                    &mut rules,
                )
            }
            for pair in rules.split(':') {
                if let Some((k, v)) = pair.split_once('=') {
                    if v.bytes().all(|x| x.is_ascii_digit() || x == 59) {
                        ls.push((k.into(), v.into()))
                    }
                }
            }
        }
        Self {
            pale,
            ls,
            icons,
            colors,
        }
    }
    fn name(&self, b: &mut String, r: Entry, n: &str) {
        let id = type_id(r);
        let mut priority = 0;
        let mut best = "";
        for (k, v) in &self.ls {
            let p = if id == 1 && k.starts_with('*') && n.ends_with(&k[1..]) {
                3
            } else if k == if r.broken { "or" } else { INDICATORS[id] } {
                2
            } else if k == "no" {
                1
            } else {
                0
            };
            if p >= priority {
                priority = p;
                best = v
            }
        }
        if priority > 0 {
            write!(b, "\x1b[{best}m").unwrap();
            return;
        }
        paint(
            self,
            if r.broken {
                "file-type.symlink.broken"
            } else {
                COLOR_KEYS[id]
            },
            b,
            if r.broken {
                124
            } else if self.pale {
                LIGHT[id]
            } else {
                DARK[id]
            },
        );
        if r.mode & 3072 != 0 {
            b.push_str("\x1b[48;5;124m")
        }
    }
}
fn permissions(b: &mut String, r: Entry, o: &Options, t: &Theme) {
    let style = o.color == "always";
    if style {
        t.name(b, r, "")
    }
    b.push(b"d.|s.llcb?"[type_id(r)] as char);
    if style {
        b.push_str(RESET)
    }
    if r.failed {
        b.push_str("?????????")
    } else if o.perm == "attributes" {
        b.push('-')
    } else if o.perm == "octal" {
        if style {
            paint(t, "permission.octal", b, 6)
        }
        write!(b, "{:04o}", r.mode & 4095).unwrap();
        if style {
            b.push_str(RESET)
        }
    } else {
        for i in 0..9 {
            let set = (r.mode >> (8 - i)) & 1 != 0;
            let mut c = if set { b"rwx"[i % 3] as char } else { '-' };
            if i % 3 == 2 && (r.mode >> (11 - i / 3)) & 1 != 0 {
                c = match (i, set) {
                    (8, true) => 't',
                    (8, false) => 'T',
                    (_, true) => 's',
                    _ => 'S',
                }
            }
            if style {
                paint(
                    t,
                    match c {
                        'r' => "permission.read",
                        'w' => "permission.write",
                        'x' => "permission.exec",
                        '-' => "permission.no-access",
                        _ => "permission.exec-sticky",
                    },
                    b,
                    match c {
                        'r' => 2,
                        'w' => 3,
                        'x' => 1,
                        '-' if t.pale => 240,
                        '-' => 245,
                        _ => 5,
                    },
                )
            }
            b.push(c);
            if style {
                b.push_str(RESET)
            }
        }
    }
    if r.marker {
        b.push('@')
    }
}
extern "C" {
    fn localtime_r(sec: *const i64, tm: *mut u64) -> *mut u64;
    fn gmtime_r(sec: *const i64, tm: *mut u64) -> *mut u64;
    fn strftime(b: *mut u8, n: usize, fmt: *const i8, tm: *const u64) -> usize;
    fn getpwuid(id: u32) -> *const *const i8;
    fn getgrgid(id: u32) -> *const *const i8;
    fn gethostname(p: *mut u8, n: usize) -> i32;
}
fn owner(id: u32, user: bool, o: &Options) -> String {
    if !o.numeric {
        unsafe {
            let p = if user { getpwuid(id) } else { getgrgid(id) };
            if !p.is_null() && !(*p).is_null() {
                let name = CStr::from_ptr(*p).to_string_lossy();
                if let Some((i, _)) = name.char_indices().nth(o.truncate) {
                    return safe(&name[..i]) + &o.marker;
                }
                return safe(&name);
            }
        }
    }
    id.to_string()
}
fn date(b: &mut String, m: Meta, mode: &str, now: i64, json: bool) {
    let sec = m.sec;
    if !(-9223372036..=9223372035).contains(&sec) {
        b.push_str(if json { "null" } else { "-" });
        return;
    }
    if mode == "relative" && !json {
        let n = sec.abs_diff(now);
        if n < 11 {
            b.push_str("now");
            return;
        }
        let (div, unit) = [
            (1, "second"),
            (60, "minute"),
            (3600, "hour"),
            (86400, "day"),
            (604800, "week"),
            (2592000, "month"),
            (31536000, "year"),
        ]
        .into_iter()
        .rev()
        .find(|x| n >= x.0)
        .unwrap();
        if sec > now {
            b.push_str("in ")
        }
        let x = n / div;
        if x == 1 {
            b.push_str(if unit == "hour" { "an" } else { "a" })
        } else {
            write!(b, "{x}").unwrap()
        }
        b.push(' ');
        b.push_str(unit);
        if x > 1 {
            b.push('s')
        }
        if sec < now {
            b.push_str(" ago")
        }
        return;
    }
    let mut tm = [0u64; 8];
    let recent = sec <= now && sec > now - 15778476;
    let temp;
    let fmt = if json {
        unsafe {
            gmtime_r(&sec, tm.as_mut_ptr());
        }
        b.push('"');
        c"%FT%T"
    } else {
        unsafe {
            localtime_r(&sec, tm.as_mut_ptr());
        }
        if mode == "iso" {
            if recent {
                c"%m-%d %H:%M"
            } else {
                c"%F"
            }
        } else if let Some(pattern) = mode.strip_prefix('+') {
            let (old, current) = pattern.split_once('\n').unwrap_or((pattern, pattern));
            let mut f = if recent { current } else { old }.to_owned();
            if f.contains('f') || f.contains("%N") {
                let frac = format!("{:09}", m.nano);
                f = f
                    .replace("%f", &frac)
                    .replace("%N", &frac)
                    .replace("%.f", &format!(".{frac}"));
                for n in [3, 6, 9] {
                    f = f
                        .replace(&format!("%{n}f"), &frac[..n])
                        .replace(&format!("%.{n}f"), &format!(".{}", &frac[..n]))
                }
            }
            temp = CString::new(f).unwrap();
            temp.as_c_str()
        } else {
            c"%a %b %e %T %Y"
        }
    };
    let mut buf = [0; 1024];
    let len = unsafe { strftime(buf.as_mut_ptr(), buf.len(), fmt.as_ptr(), tm.as_ptr()) };
    b.push_str(&String::from_utf8_lossy(&buf[..len]));
    if json {
        if m.nano != 0 {
            write!(b, ".{:09}", m.nano).unwrap();
            while b.ends_with('0') {
                b.pop();
            }
        }
        b.push_str("Z\"")
    }
}
fn json_entry(b: &mut String, batch: &Batch, i: usize, parent: &str) {
    let n = batch.name(i);
    let r = batch.rows[i];
    let m = batch.data[i];
    b.push_str("{\"name\":");
    escape(b, n, true, true);
    b.push_str(",\"path\":");
    escape(b, &child(parent, n), true, true);
    let ty = [
        "directory",
        "file",
        "pipe",
        "socket",
        "file",
        "symlink",
        "symlink",
        "char-device",
        "block-device",
        "special",
    ][type_id(r)];
    write!(b,",\"type\":\"{ty}\",\"size\":{},\"uid\":{},\"gid\":{},\"mode\":{},\"inode\":{},\"links\":{},\"date\":",m.size,m.uid,m.gid,r.mode,batch.inodes[i],m.links).unwrap();
    date(b, m, "", 0, true);
    if let Some(dest) = batch.targets.get(&i) {
        b.push_str(",\"target\":");
        escape(b, dest, true, true)
    }
    b.push('}')
}
fn label(k: &str) -> &'static str {
    match k {
        "permission" => "Permissions",
        "user" => "User",
        "group" => "Group",
        "size" | "size_value" => "Size",
        "date" => "Date Modified",
        "inode" => "INode",
        "links" => "Links",
        "allocated_size" => "Allocated Size",
        "git" => "Git",
        "context" => "Context",
        _ => "Name",
    }
}
fn right(k: &str) -> bool {
    matches!(
        k,
        "size" | "size_value" | "allocated_size" | "links" | "inode"
    )
}
fn columns(available: usize, w: usize, n: usize) -> usize {
    1.max(n.min(available.saturating_add(2) / (w + 2)))
}
fn pad(b: &mut String, n: usize) {
    b.extend(std::iter::repeat_n(' ', n))
}
struct Render {
    out: io::BufWriter<fs::File>,
    line: String,
    field: String,
    owners: HashMap<(u32, bool), String>,
    theme: Theme,
    now: i64,
    emitted: bool,
    host: String,
}
impl Render {
    fn new(o: &mut Options) -> Self {
        use std::os::fd::FromRawFd;
        let mut host = String::new();
        if o.link == "always" {
            let mut a = [0; 256];
            if unsafe { gethostname(a.as_mut_ptr(), 256) } == 0 {
                host = String::from_utf8_lossy(a.split(|&x| x == 0).next().unwrap()).into_owned()
            }
        }
        Self {
            out: io::BufWriter::with_capacity(65536, unsafe { fs::File::from_raw_fd(1) }),
            line: String::new(),
            field: String::new(),
            owners: HashMap::new(),
            theme: Theme::new(o),
            now: SystemTime::now()
                .duration_since(UNIX_EPOCH)
                .unwrap()
                .as_secs() as i64,
            emitted: false,
            host,
        }
    }
    fn emit(&mut self, json: bool) -> io::Result<()> {
        if !json {
            self.line.push('\n')
        }
        self.out.write_all(self.line.as_bytes())?;
        self.line.clear();
        self.emitted = true;
        Ok(())
    }
    fn field(&mut self, o: &Options, batch: &Batch, i: usize, k: &str, dir: &str) {
        let b = &mut self.field;
        b.clear();
        let r = batch.rows[i];
        let style = o.color == "always";
        let t = &self.theme;
        let color = |dark, light| if t.pale { light } else { dark };
        if k == "name" {
            let n = batch.name(i);
            let name = if o.layout == "tree" && dir.is_empty() {
                std::path::Path::new(n)
                    .file_name()
                    .and_then(|v| v.to_str())
                    .unwrap_or(n)
            } else {
                n
            };
            if o.link == "always" {
                b.push_str("\x1b]8;;file://");
                uri(b, &self.host);
                if !n.starts_with('/') {
                    uri(b, dir);
                    if !dir.ends_with('/') {
                        b.push('/')
                    }
                }
                uri(b, n);
                b.push_str("\x1b\\")
            }
            if style {
                t.name(b, r, name)
            }
            if o.icon == "always" {
                b.push_str(icon(t, r, name, o.theme == "unicode"));
                b.push_str(&o.separator)
            }
            escape(b, name, o.literal, false);
            if style {
                b.push_str(RESET)
            }
            if o.link == "always" {
                b.push_str("\x1b]8;;\x1b\\")
            }
            b.push_str(indicator(r, &o.indicator));
            if r.kind == 10 {
                if let Some(dest) = batch.targets.get(&i) {
                    b.push(' ');
                    b.push_str(&o.arrow);
                    b.push(' ');
                    if style {
                        t.name(b, r, dest)
                    }
                    escape(b, dest, true, false);
                    if style {
                        b.push_str(RESET)
                    }
                }
            }
            return;
        }
        if k == "permission" {
            permissions(b, r, o, t);
            return;
        }
        if k == "git" {
            for c in [r.git >> 4, r.git & 15] {
                if style {
                    paint(
                        t,
                        "git-status.default",
                        b,
                        [245, 245, 245, 2, 2, 3, 1, 2, 3, 1][c as usize],
                    )
                }
                b.push(b"-.IN?TDRMC"[c as usize] as char);
                if style {
                    b.push_str(RESET)
                }
            }
            return;
        }
        if r.failed || k == "context" {
            b.push('?');
            return;
        }
        if matches!(k, "inode" | "allocated_size") {
            if style {
                paint(t, "inode.valid", b, color(13, 90))
            }
            if k == "inode" {
                write!(b, "{}", batch.inodes[i]).unwrap()
            } else if o.human {
                size(b, batch.allocated[i], &o.size, false, false)
            } else {
                write!(b, "{}", batch.allocated[i].div_ceil(1024)).unwrap()
            }
        } else {
            let m = batch.data[i];
            match k {
                "user" | "group" => {
                    let user = k == "user";
                    if style {
                        paint(t, k, b, if user { color(230, 26) } else { color(187, 28) })
                    }
                    let id = if user { m.uid } else { m.gid };
                    b.push_str(
                        self.owners
                            .entry((id, user))
                            .or_insert_with(|| owner(id, user, o)),
                    )
                }
                "links" => {
                    if style {
                        paint(t, "links.valid", b, color(13, 90))
                    }
                    write!(b, "{}", m.links).unwrap()
                }
                "date" => {
                    if style {
                        paint(
                            t,
                            if m.sec > self.now - 3600 {
                                "date.hour-old"
                            } else if m.sec > self.now - 86400 {
                                "date.day-old"
                            } else {
                                "date.older"
                            },
                            b,
                            if m.sec > self.now - 3600 {
                                color(40, 28)
                            } else if m.sec > self.now - 86400 {
                                color(42, 34)
                            } else {
                                color(36, 30)
                            },
                        )
                    }
                    date(b, m, &o.date, self.now, false)
                }
                _ => {
                    let x = m.size;
                    if style {
                        paint(
                            t,
                            if x < 1048576 {
                                "size.small"
                            } else if x < 1073741824 {
                                "size.medium"
                            } else {
                                "size.large"
                            },
                            b,
                            if x < 1048576 {
                                color(229, 130)
                            } else if x < 1073741824 {
                                color(216, 166)
                            } else {
                                color(172, 124)
                            },
                        )
                    }
                    if matches!(r.kind, 2 | 6) {
                        write!(
                            b,
                            "{}, {}",
                            ((x >> 8) & 4095) | ((x >> 32) & 0xfffff000),
                            (x & 255) | ((x >> 12) & 0xffffff00)
                        )
                        .unwrap()
                    } else {
                        size(b, x, &o.size, o.thousands == "en", k == "size_value")
                    }
                }
            }
        }
        if style {
            b.push_str(RESET)
        }
    }
    fn measure(&mut self, b: &Batch, v: &[u32], o: &Options, dir: &str) -> Vec<usize> {
        let mut sizes = vec![0; o.blocks.len()];
        for (j, k) in o.blocks.iter().enumerate() {
            if o.header && o.layout != "grid" {
                sizes[j] = label(k).len()
            }
            if j + 1 == sizes.len() && o.layout != "grid" && !right(k) && !o.header {
                continue;
            }
            for &i in v {
                self.field(o, b, i as usize, k, dir);
                sizes[j] = sizes[j].max(width(&self.field))
            }
        }
        sizes
    }
    fn edge(&mut self, levels: &[bool], last: bool, o: &Options) {
        if o.color == "always" {
            paint(
                &self.theme,
                "tree-edge",
                &mut self.line,
                if self.theme.pale { 240 } else { 245 },
            )
        }
        for &more in levels {
            self.line.push_str(if more { "│   " } else { "    " })
        }
        self.line.push_str(if last { "└── " } else { "├── " });
        if o.color == "always" {
            self.line.push_str(RESET)
        }
    }
    fn headings(&mut self, o: &Options, sizes: &[usize], indent: usize) -> io::Result<()> {
        pad(&mut self.line, indent);
        for (j, k) in o.blocks.iter().enumerate() {
            let title = label(k);
            let gap = sizes[j].saturating_sub(title.len());
            if j > 0 {
                self.line.push(' ')
            }
            if o.color == "always" {
                self.line.push_str("\x1b[4m")
            }
            pad(&mut self.line, gap / 2);
            self.line.push_str(title);
            if j + 1 < sizes.len() || o.color == "always" {
                pad(&mut self.line, gap - gap / 2)
            }
            if o.color == "always" {
                self.line.push_str(RESET)
            }
        }
        self.emit(false)
    }
    fn cell(
        &mut self,
        b: &Batch,
        i: usize,
        o: &Options,
        dir: &str,
        sizes: &[usize],
        fill: bool,
        branch: Option<(&[bool], bool)>,
    ) {
        let at = o.blocks.iter().position(|k| k == "name").unwrap_or(0);
        for (j, k) in o.blocks.iter().enumerate() {
            if j > 0 {
                self.line.push(' ')
            }
            if at == j {
                if let Some((levels, last)) = branch {
                    self.edge(levels, last, o)
                }
            }
            self.field(o, b, i, k, dir);
            let align = right(k) || fill || j + 1 < sizes.len();
            let gap = if align {
                sizes[j].saturating_sub(width(&self.field))
            } else {
                0
            };
            if right(k) {
                pad(&mut self.line, gap)
            }
            self.line.push_str(&self.field);
            if !right(k) {
                pad(&mut self.line, gap)
            }
        }
    }
    fn listing(
        &mut self,
        b: &Batch,
        v: &[u32],
        o: &Options,
        dir: &str,
        parent: &str,
        indent: usize,
    ) -> io::Result<()> {
        if o.json {
            for &i in v {
                if self.emitted {
                    self.line.push_str(",\n")
                }
                json_entry(&mut self.line, b, i as usize, parent);
                self.emit(true)?
            }
            return Ok(());
        }
        let sizes = self.measure(b, v, o, dir);
        if o.header && o.layout != "grid" {
            self.headings(o, &sizes, indent)?
        }
        let w = sizes.len().saturating_sub(1) + sizes.iter().sum::<usize>();
        let cols = if o.layout == "grid" {
            columns(o.width.saturating_sub(indent), w, v.len())
        } else {
            1
        };
        let rows = v.len().div_ceil(cols);
        let per = if cols > 1 && sizes.len() > 1 {
            v.chunks(rows)
                .map(|c| self.measure(b, c, o, dir))
                .collect::<Vec<_>>()
        } else {
            vec![]
        };
        for row in 0..rows {
            pad(&mut self.line, indent);
            for p in (row..v.len()).step_by(rows) {
                if p != row {
                    pad(&mut self.line, 2)
                }
                self.cell(
                    b,
                    v[p] as usize,
                    o,
                    dir,
                    per.get(p / rows).unwrap_or(&sizes),
                    p + rows < v.len(),
                    None,
                )
            }
            self.emit(false)?
        }
        Ok(())
    }
    fn walk(&mut self, s: &mut Scan, o: &Options, root: &str, multiple: bool) -> io::Result<()> {
        #[derive(Default)]
        struct Frame {
            path: String,
            absolute: String,
            depth: usize,
            b: Batch,
            v: Vec<u32>,
            widths: Vec<usize>,
            pos: usize,
            opened: bool,
            rules: usize,
            weight: usize,
        }
        let tree = o.layout == "tree";
        let mut ids = vec![];
        let mut levels = vec![];
        let mut stack = vec![Frame {
            path: root.into(),
            ..Default::default()
        }];
        let (mut retained, mut budget) = (0, 262144);
        'outer: while let Some(mut f) = stack.pop() {
            retained -= f.weight;
            if !f.opened {
                if f.pos > 0 {
                    s.rules.truncate(f.rules);
                    ids.truncate(f.depth)
                }
                f.rules = s.rules.len();
                match s.dir(o, &f.path, &mut ids) {
                    Ok(b) => f.b = b,
                    Err(e) => {
                        s.error(if f.depth == 0 { 2 } else { 1 }, &f.path, e);
                        s.rules.truncate(f.rules);
                        levels.truncate(f.depth.saturating_sub(1));
                        continue;
                    }
                }
                f.absolute = if o.link == "always" {
                    absolute(&f.path)
                } else if tree {
                    f.path.clone()
                } else {
                    String::new()
                };
                f.v = f.b.order(o);
                budget = budget.max(f.b.names.len() + f.v.len() * 80 + f.b.targets.len() * 4096);
                f.opened = true;
                if tree {
                    f.widths = self.measure(&f.b, &f.v, o, &f.absolute)
                } else {
                    if f.pos == 0 {
                        if !o.json && (multiple || o.recursive) {
                            if self.emitted {
                                self.line.push('\n')
                            }
                            pad(&mut self.line, f.depth * 2);
                            escape(&mut self.line, &f.path, true, false);
                            self.line.push(':');
                            self.emit(false)?
                        }
                        self.listing(
                            &f.b,
                            &f.v,
                            o,
                            &f.absolute,
                            &f.path,
                            if o.recursive { (f.depth + 1) * 2 } else { 0 },
                        )?;
                        if o.recursive {
                            self.out.flush()?
                        }
                    }
                    let mut pending = Batch::default();
                    if o.recursive && f.depth + 1 < o.depth {
                        for &i in &f.v {
                            let i = i as usize;
                            let r = f.b.rows[i];
                            if r.kind == 4 && !matches!(f.b.name(i), "." | "..") {
                                pending.append(r, f.b.name(i))
                            }
                        }
                    }
                    f.b = pending;
                    f.v = (0..f.b.rows.len() as u32).collect()
                }
            }
            while f.pos < f.v.len() {
                if tree && f.pos >= o.limit {
                    self.edge(&levels, true, o);
                    write!(self.line, "... and {} more", f.v.len() - f.pos).unwrap();
                    self.emit(false)?;
                    break;
                }
                let i = f.v[f.pos] as usize;
                f.pos += 1;
                let last = f.pos == f.v.len();
                if tree {
                    self.cell(
                        &f.b,
                        i,
                        o,
                        &f.absolute,
                        &f.widths,
                        false,
                        Some((&levels, last)),
                    );
                    self.emit(false)?
                }
                if f.b.rows[i].kind != 4 || f.depth + 1 >= o.depth {
                    continue;
                }
                let n = f.b.name(i);
                if matches!(n, "." | "..") {
                    continue;
                }
                let next = Frame {
                    path: child(&f.path, n),
                    depth: f.depth + 1,
                    ..Default::default()
                };
                if tree {
                    levels.push(!last);
                    self.out.flush()?
                }
                f.weight = f.b.names.len() + f.v.len() * 80 + f.b.targets.len() * 4096;
                if last || retained + f.weight > budget {
                    f.b = Batch::default();
                    f.v = vec![];
                    f.widths = vec![];
                    f.weight = 0;
                    f.opened = last
                }
                retained += f.weight;
                stack.push(f);
                stack.push(next);
                continue 'outer;
            }
            s.rules.truncate(f.rules);
            ids.truncate(f.depth);
            if tree && f.depth > 0 {
                levels.truncate(f.depth - 1)
            }
        }
        Ok(())
    }
}
fn absolute(p: &str) -> String {
    fs::canonicalize(p)
        .map(|x| x.to_string_lossy().into_owned())
        .unwrap_or_else(|_| p.into())
}
pub fn run(o: &mut Options) -> io::Result<i32> {
    let mut r = Render::new(o);
    let mut s = Scan::new(o);
    let args = s.args(o);
    let v = args.order(o);
    if o.json {
        r.out.write_all(b"[")?
    }
    if o.layout == "tree" {
        let sizes = r.measure(&args, &v, o, "");
        if o.header {
            r.headings(o, &sizes, 0)?
        }
        for &i in &v {
            let i = i as usize;
            r.cell(&args, i, o, "", &sizes, false, None);
            r.emit(false)?;
            r.out.flush()?;
            if args.rows[i].kind == 4 && o.depth > 0 {
                r.walk(&mut s, o, args.name(i), false)?
            }
        }
    } else {
        let (files, dirs): (Vec<_>, Vec<_>) = v
            .iter()
            .copied()
            .partition(|&i| args.rows[i as usize].kind != 4 || o.dirs);
        if !files.is_empty() {
            let cwd = if o.link == "always" {
                absolute(".")
            } else {
                String::new()
            };
            r.listing(&args, &files, o, &cwd, "", 0)?
        }
        for i in dirs {
            r.walk(&mut s, o, args.name(i as usize), v.len() > 1)?
        }
    }
    if o.json {
        r.out.write_all(b"]\n")?
    }
    r.out.flush()?;
    Ok(s.code)
}
