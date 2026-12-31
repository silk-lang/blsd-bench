//! File status, sorted directory listings, path joining, file type names
//! and mode strings (spec/standard.md 1). Nothing here follows a symbolic
//! link unless it says so.

use std::ffi::OsStr;
use std::fs::{self, Metadata};
use std::io;
use std::os::unix::ffi::{OsStrExt, OsStringExt};
use std::os::unix::fs::{FileTypeExt, MetadataExt};
use std::path::Path;

use crate::shared::diag;

fn path(p: &[u8]) -> &Path {
    Path::new(OsStr::from_bytes(p))
}

/// lstat(2).
pub fn lstat(p: &[u8]) -> io::Result<Metadata> {
    fs::symlink_metadata(path(p))
}

/// stat(2), following symbolic links.
pub fn stat(p: &[u8]) -> io::Result<Metadata> {
    fs::metadata(path(p))
}

/// lstat, reporting a failure with the file diagnostic.
pub fn lstat_or_report(p: &[u8]) -> Option<Metadata> {
    lstat(p).map_err(|e| diag::file_error(p, &e)).ok()
}

/// Entry names of a directory sorted by unsigned bytes, without `.`/`..`.
pub fn list_dir(p: &[u8]) -> io::Result<Vec<Vec<u8>>> {
    let mut names = fs::read_dir(path(p))?.map(|e| e.map(|e| e.file_name().into_vec())).collect::<io::Result<Vec<_>>>()?;
    names.sort_unstable();
    Ok(names)
}

/// list_dir, reporting a failure with the file diagnostic.
pub fn list_dir_or_report(p: &[u8]) -> Option<Vec<Vec<u8>>> {
    list_dir(p).map_err(|e| diag::file_error(p, &e)).ok()
}

/// The target of a symbolic link.
pub fn read_link(p: &[u8]) -> io::Result<Vec<u8>> {
    fs::read_link(path(p)).map(|t| t.into_os_string().into_vec())
}

/// The canonical absolute path (realpath(3)).
pub fn real_path(p: &[u8]) -> io::Result<Vec<u8>> {
    fs::canonicalize(path(p)).map(|t| t.into_os_string().into_vec())
}

/// parent + `/` (unless parent already ends with one) + name.
pub fn child(parent: &[u8], name: &[u8]) -> Vec<u8> {
    let mut p = Vec::with_capacity(parent.len() + 1 + name.len());
    p.extend_from_slice(parent);
    push_name(&mut p, name);
    p
}

/// Turns path into that of its child name; returns its length before, to
/// truncate it to when the child is done.
pub fn push_name(path: &mut Vec<u8>, name: &[u8]) -> usize {
    let len = path.len();
    if !path.ends_with(b"/") {
        path.push(b'/');
    }
    path.extend_from_slice(name);
    len
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Kind {
    Regular,
    Directory,
    Symlink,
    Fifo,
    Other,
}

pub fn kind(m: &Metadata) -> Kind {
    let t = m.file_type();
    if t.is_file() {
        Kind::Regular
    } else if t.is_dir() {
        Kind::Directory
    } else if t.is_symlink() {
        Kind::Symlink
    } else if t.is_fifo() {
        Kind::Fifo
    } else {
        Kind::Other
    }
}

pub fn type_name(m: &Metadata) -> &'static str {
    match kind(m) {
        Kind::Regular => "regular file",
        Kind::Directory => "directory",
        Kind::Symlink => "symbolic link",
        Kind::Fifo => "fifo",
        Kind::Other => "other",
    }
}

/// Type letter and nine permission letters, e.g. `drwxr-xr-x`.
pub fn mode_string(m: &Metadata) -> [u8; 10] {
    let mut s = *b"?rwxrwxrwx";
    s[0] = match kind(m) {
        Kind::Regular => b'-',
        Kind::Directory => b'd',
        Kind::Symlink => b'l',
        Kind::Fifo => b'p',
        Kind::Other => b'?',
    };
    for i in 0..9 {
        if m.mode() & (0o400 >> i) == 0 {
            s[i + 1] = b'-';
        }
    }
    s
}

/// Modification time in whole seconds, truncated toward zero.
pub fn mtime_secs(m: &Metadata) -> i64 {
    m.mtime() + i64::from(m.mtime() < 0 && m.mtime_nsec() > 0)
}

// ---------------------------------------------------------------- full tier

/// An io::Error for a raw errno value.
pub fn errno(code: i32) -> io::Error {
    io::Error::from_raw_os_error(code)
}

pub const EIO: i32 = 5;
pub const EISDIR: i32 = 21;
pub const EXDEV: i32 = 18;
pub const O_NONBLOCK: i32 = 0o4000;

/// Mode bits of a file (permissions and special bits).
pub fn mode_bits(m: &Metadata) -> u32 {
    m.mode() & 0o7777
}

/// Whether p names a directory, following symbolic links.
pub fn is_dir(p: &[u8]) -> bool {
    stat(p).is_ok_and(|m| m.is_dir())
}

/// The last component: trailing slashes ignored, `/` for a path of only
/// slashes, empty for the empty path.
pub fn last_component(p: &[u8]) -> &[u8] {
    let end = p.iter().rposition(|&b| b != b'/').map_or(0, |i| i + 1);
    if end == 0 {
        return if p.is_empty() { b"" } else { b"/" };
    }
    let s = &p[..end];
    s.iter().rposition(|&b| b == b'/').map_or(s, |i| &s[i + 1..])
}

/// Type letter from a st_mode value and nine permission letters.
pub fn mode_string_bits(mode: u32) -> [u8; 10] {
    let mut s = *b"?rwxrwxrwx";
    s[0] = match mode & 0o170000 {
        0o100000 => b'-',
        0o040000 => b'd',
        0o120000 => b'l',
        0o010000 => b'p',
        _ => b'?',
    };
    for i in 0..9 {
        if mode & (0o400 >> i) == 0 {
            s[i + 1] = b'-';
        }
    }
    s
}

/// A mode operand (spec/full.md 1).
pub enum Mode {
    Octal(u32),
    /// (who mask, operator, permission letters) clauses.
    Symbolic(Vec<(u32, u8, Vec<u8>)>),
}

/// Parses a mode operand; anything else is `invalid argument: MODE`.
pub fn parse_mode(s: &[u8]) -> Result<Mode, i32> {
    if (1..=4).contains(&s.len()) && s.iter().all(|c| (b'0'..=b'7').contains(c)) {
        return Ok(Mode::Octal(s.iter().fold(0, |v, &c| v * 8 + u32::from(c - b'0'))));
    }
    let bad = || diag::usage("invalid argument: ", s);
    let mut clauses = Vec::new();
    for cl in s.split(|&b| b == b',') {
        let mut i = 0;
        let mut who = 0;
        while i < cl.len() && b"ugoa".contains(&cl[i]) {
            who |= match cl[i] {
                b'u' => 0o700,
                b'g' => 0o070,
                b'o' => 0o007,
                _ => 0o777,
            };
            i += 1;
        }
        if i >= cl.len() || !b"+-=".contains(&cl[i]) {
            return Err(bad());
        }
        let perms = &cl[i + 1..];
        if perms.iter().any(|c| !b"rwxX".contains(c)) {
            return Err(bad());
        }
        clauses.push((if who == 0 { 0o777 } else { who }, cl[i], perms.to_vec()));
    }
    Ok(Mode::Symbolic(clauses))
}

impl Mode {
    /// The new mode for a file whose mode is `cur`.
    pub fn apply(&self, cur: u32, is_dir: bool) -> u32 {
        let clauses = match self {
            Mode::Octal(v) => return *v,
            Mode::Symbolic(c) => c,
        };
        let mut m = cur;
        for (who, op, perms) in clauses {
            let mut bits = 0;
            for &c in perms {
                bits |= match c {
                    b'r' => 0o444,
                    b'w' => 0o222,
                    b'x' => 0o111,
                    _ if is_dir || m & 0o111 != 0 => 0o111,
                    _ => 0,
                };
            }
            bits &= who;
            m = match op {
                b'+' => m | bits,
                b'-' => m & !bits,
                _ => (m & !who) | bits,
            };
        }
        m
    }
}

/// chmod(2), following symbolic links.
pub fn chmod(p: &[u8], mode: u32) -> io::Result<()> {
    use std::os::unix::fs::PermissionsExt;
    fs::set_permissions(path(p), fs::Permissions::from_mode(mode))
}

#[repr(C)]
struct Timespec {
    sec: i64,
    nsec: i64,
}

extern "C" {
    fn utimensat(dirfd: i32, path: *const std::ffi::c_char, times: *const Timespec, flags: i32) -> i32;
    fn mkfifo(path: *const std::ffi::c_char, mode: u32) -> i32;
}

const AT_FDCWD: i32 = -100;

fn cpath(p: &[u8]) -> io::Result<std::ffi::CString> {
    std::ffi::CString::new(p).map_err(|_| errno(2))
}

/// Sets access and modification time to (seconds, nanoseconds), or to the
/// current time; follows symbolic links.
pub fn set_times(p: &[u8], t: Option<(i64, i64)>) -> io::Result<()> {
    let c = cpath(p)?;
    let ts = t.map(|(sec, nsec)| [Timespec { sec, nsec }, Timespec { sec, nsec }]);
    let ptr = ts.as_ref().map_or(std::ptr::null(), |a| a.as_ptr());
    // SAFETY: c is a NUL-terminated path; ptr is null or two timespecs.
    if unsafe { utimensat(AT_FDCWD, c.as_ptr(), ptr, 0) } == 0 {
        Ok(())
    } else {
        Err(io::Error::last_os_error())
    }
}

/// The modification time of m as (seconds, nanoseconds).
pub fn mtime(m: &Metadata) -> (i64, i64) {
    (m.mtime(), m.mtime_nsec())
}

/// mkfifo(3) with mode (before the umask).
pub fn make_fifo(p: &[u8], mode: u32) -> io::Result<()> {
    let c = cpath(p)?;
    // SAFETY: c is a NUL-terminated path.
    if unsafe { mkfifo(c.as_ptr(), mode) } == 0 {
        Ok(())
    } else {
        Err(io::Error::last_os_error())
    }
}

/// mkdir(2) with mode (before the umask).
pub fn make_dir(p: &[u8], mode: u32) -> io::Result<()> {
    use std::os::unix::fs::DirBuilderExt;
    fs::DirBuilder::new().mode(mode).create(path(p))
}

/// Destination rules (spec/full.md 1): (source, destination) pairs.
/// (source, destination) path pairs.
pub type Pairs = Vec<(Vec<u8>, Vec<u8>)>;

pub fn dest_pairs(ops: &[Vec<u8>]) -> Result<Pairs, i32> {
    let Some((dest, srcs)) = ops.split_last().filter(|_| ops.len() >= 2) else {
        return Err(diag::usage("missing operand", b""));
    };
    if is_dir(dest) {
        return Ok(srcs.iter().map(|s| (s.clone(), child(dest, last_component(s)))).collect());
    }
    if srcs.len() > 1 {
        let mut msg = dest.clone();
        msg.extend_from_slice(b": Not a directory");
        diag::error(&msg);
        return Err(2);
    }
    Ok(vec![(srcs[0].clone(), dest.clone())])
}

/// Whole contents of a named file.
pub fn read_file(p: &[u8]) -> io::Result<Vec<u8>> {
    fs::read(path(p))
}

/// Opens p for writing with extra open flags, creating it with `mode`
/// (before the umask); `truncate` empties an existing file.
pub fn open_write(p: &[u8], truncate: bool, mode: u32, flags: i32) -> io::Result<fs::File> {
    use std::os::unix::fs::OpenOptionsExt;
    fs::OpenOptions::new().write(true).create(true).truncate(truncate).mode(mode).custom_flags(flags).open(path(p))
}

/// Creates or truncates name (mode 0666) and writes data; reports a
/// failure and returns false.
pub fn put_file(name: &[u8], data: &[u8]) -> bool {
    use std::io::Write;
    match open_write(name, true, 0o666, 0).and_then(|mut f| f.write_all(data)) {
        Ok(()) => true,
        Err(e) => {
            diag::file_error(name, &e);
            false
        }
    }
}

/// Removes a directory tree depth first, not following symbolic links;
/// with `force` vanished entries are ignored. Reports failures; true when
/// everything was removed.
pub fn remove_tree(p: &[u8], force: bool) -> bool {
    let Some(names) = list_dir_or_report(p) else { return false };
    let mut ok = true;
    for n in names {
        let c = child(p, &n);
        let m = match lstat(&c) {
            Ok(m) => m,
            Err(e) => {
                if !(force && e.kind() == io::ErrorKind::NotFound) {
                    diag::file_error(&c, &e);
                    ok = false;
                }
                continue;
            }
        };
        if m.is_dir() {
            ok = remove_tree(&c, force) && ok;
        } else if let Err(e) = fs::remove_file(path(&c)) {
            diag::file_error(&c, &e);
            ok = false;
        }
    }
    if let Err(e) = fs::remove_dir(path(p)) {
        if ok {
            diag::file_error(p, &e);
        }
        return false;
    }
    ok
}

/// realpath(3) that resolves the existing part of p and keeps the rest as
/// written (no error for missing components).
pub fn real_path_lenient(p: &[u8]) -> Vec<u8> {
    let mut todo: Vec<Vec<u8>> = Vec::new();
    let push_parts = |todo: &mut Vec<Vec<u8>>, s: &[u8]| {
        for part in s.split(|&b| b == b'/').rev() {
            if !part.is_empty() && part != b"." {
                todo.push(part.to_vec());
            }
        }
    };
    let mut resolved: Vec<u8> = Vec::new();
    if !p.starts_with(b"/") {
        let cwd = std::env::current_dir().map(|d| d.into_os_string().into_vec()).unwrap_or_default();
        push_parts(&mut todo, p);
        push_parts(&mut todo, &cwd);
    } else {
        push_parts(&mut todo, p);
    }
    let mut links = 0;
    while let Some(part) = todo.pop() {
        if part == b".." {
            let k = resolved.iter().rposition(|&b| b == b'/').unwrap_or(0);
            resolved.truncate(k);
            continue;
        }
        let mut next = resolved.clone();
        next.push(b'/');
        next.extend_from_slice(&part);
        if links < 40 && lstat(&next).is_ok_and(|m| m.file_type().is_symlink()) {
            if let Ok(target) = read_link(&next) {
                links += 1;
                if target.starts_with(b"/") {
                    resolved.clear();
                }
                push_parts(&mut todo, &target);
                continue;
            }
        }
        resolved = next;
    }
    if resolved.is_empty() {
        resolved.push(b'/');
    }
    resolved
}

fn report(p: &[u8], e: &io::Error, failed: &mut bool) {
    diag::file_error(p, e);
    *failed = true;
}

/// Copies permission bits and modification time (also as access time).
fn set_attrs(dst: &[u8], m: &Metadata, failed: &mut bool) {
    if let Err(e) = chmod(dst, mode_bits(m)).and_then(|()| set_times(dst, Some(mtime(m)))) {
        diag::file_error(dst, &e);
        *failed = true;
    }
}

/// Copies src to dst as cp does (spec/full.md cp): `rec` is -r, `keep`
/// is -p. Failures are reported and set `failed`.
pub fn copy_entry(src: &[u8], dst: &[u8], rec: bool, keep: bool, failed: &mut bool) {
    let m = match if rec { lstat(src) } else { stat(src) } {
        Ok(m) => m,
        Err(e) => return report(src, &e, failed),
    };
    match kind(&m) {
        Kind::Directory => {
            if !rec {
                return report(src, &errno(EISDIR), failed);
            }
            let rs = real_path_lenient(src);
            let rd = real_path_lenient(dst);
            let mut base = rs.clone();
            while base.last() == Some(&b'/') {
                base.pop();
            }
            base.push(b'/');
            if rd == rs || rd.starts_with(&base) {
                let mut msg = src.to_vec();
                msg.extend_from_slice(b": cannot copy a directory into itself");
                diag::error(&msg);
                *failed = true;
                return;
            }
            if let Err(e) = make_dir(dst, mode_bits(&m) & 0o777) {
                if !(e.kind() == io::ErrorKind::AlreadyExists && is_dir(dst)) {
                    return report(dst, &e, failed);
                }
            }
            match list_dir(src) {
                Ok(names) => {
                    for n in names {
                        copy_entry(&child(src, &n), &child(dst, &n), rec, keep, failed);
                    }
                }
                Err(e) => {
                    diag::file_error(src, &e);
                    *failed = true;
                }
            }
            if keep {
                set_attrs(dst, &m, failed);
            }
        }
        Kind::Regular => {
            if let Ok(d) = stat(dst) {
                if d.dev() == m.dev() && d.ino() == m.ino() {
                    let mut msg = src.to_vec();
                    msg.extend_from_slice(b": same file");
                    diag::error(&msg);
                    *failed = true;
                    return;
                }
            }
            let data = match read_file(src) {
                Ok(d) => d,
                Err(e) => return report(src, &e, failed),
            };
            if !put_file(dst, &data) {
                *failed = true;
            } else if keep {
                set_attrs(dst, &m, failed);
            }
        }
        Kind::Symlink if rec => {
            let made = read_link(src).and_then(|t| std::os::unix::fs::symlink(OsStr::from_bytes(&t), path(dst)));
            if let Err(e) = made {
                report(dst, &e, failed);
            }
        }
        Kind::Fifo if rec => {
            if let Err(e) = make_fifo(dst, 0o666) {
                return report(dst, &e, failed);
            }
            if keep {
                set_attrs(dst, &m, failed);
            }
        }
        _ => report(src, &errno(EIO), failed),
    }
}
