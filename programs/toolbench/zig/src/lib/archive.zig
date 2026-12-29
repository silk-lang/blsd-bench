//! Shared archive code (tar, ar, cpio, uudecode): unsafe member names,
//! numeric header fields, and member extraction with deferred directory times.
const std = @import("std");
const diag = @import("diag.zig");
const fsx = @import("fsx.zig");

pub const SysError = diag.SysError;

/// An unsafe member name (spec/full.md section 1): absolute, or with a
/// `..` component.
pub fn isUnsafeName(name: []const u8) bool {
    if (name.len > 0 and name[0] == '/') return true;
    var it = std.mem.splitScalar(u8, name, '/');
    while (it.next()) |c| if (std.mem.eql(u8, c, "..")) return true;
    return false;
}

/// A tar numeric field: leading spaces, then octal digits up to a NUL or
/// space (an empty field is 0); null when another byte appears.
pub fn parseOctal(field: []const u8) ?u64 {
    var i: usize = 0;
    while (i < field.len and field[i] == ' ') i += 1;
    var v: u64 = 0;
    while (i < field.len and field[i] != 0 and field[i] != ' ') : (i += 1) {
        const c = field[i];
        if (c < '0' or c > '7') return null;
        v = v *% 8 +% (c - '0');
    }
    return v;
}

/// The bytes of field before its first NUL.
pub fn cstr(field: []const u8) []const u8 {
    return field[0 .. std.mem.indexOfScalar(u8, field, 0) orelse field.len];
}

/// v as at least `width` zero-padded octal digits, in out.
pub fn octal(out: []u8, v: u64, width: usize) []u8 {
    return formatPadded(out, v, 8, width, false);
}

/// v as at least `width` zero-padded uppercase hexadecimal digits, in out.
pub fn hexUpper(out: []u8, v: u64, width: usize) []u8 {
    return formatPadded(out, v, 16, width, true);
}

fn formatPadded(out: []u8, v: u64, base: u64, width: usize, upper: bool) []u8 {
    const digits = if (upper) "0123456789ABCDEF" else "0123456789abcdef";
    var tmp: [64]u8 = undefined;
    var n: usize = 0;
    var x = v;
    while (true) {
        tmp[n] = digits[@intCast(x % base)];
        n += 1;
        x /= base;
        if (x == 0) break;
    }
    const total = @max(n, width);
    @memset(out[0 .. total - n], '0');
    for (0..n) |k| out[total - 1 - k] = tmp[k];
    return out[0..total];
}

/// The member kinds that are extracted.
pub const Kind = enum { file, dir, link };

pub const Member = struct {
    name: []const u8,
    kind: Kind,
    mode: u64,
    mtime: i64,
    data: []const u8 = "",
    link: []const u8 = "",
};

const DirTime = struct { path: []const u8, mtime: i64 };

/// Extracts members below the current directory, recording directories so
/// that their modification times are set after their contents.
pub const Extractor = struct {
    make_parents: bool,
    dirs: std.ArrayList(DirTime) = .empty,

    pub fn extract(x: *Extractor, m: Member) SysError!void {
        if (x.make_parents) {
            const trimmed = std.mem.trimEnd(u8, m.name, "/");
            if (std.mem.lastIndexOfScalar(u8, trimmed, '/')) |k| {
                if (k > 0) try makeDirs(trimmed[0..k]);
            }
        }
        switch (m.kind) {
            .dir => {
                fsx.mkdir(m.name, 0o777) catch |e| {
                    if (!(e == error.Exist and fsx.isDir(m.name))) return e;
                };
                try fsx.chmod(m.name, @intCast(m.mode & 0o7777));
                x.dirs.append(diag.gpa, .{ .path = m.name, .mtime = m.mtime }) catch diag.oom();
            },
            .file => {
                try removeNonDir(m.name);
                const fd = try fsx.open(m.name, .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = true }, 0o600);
                {
                    defer fsx.close(fd);
                    try fsx.writeAll(fd, m.data);
                    try fsx.fchmod(fd, @intCast(m.mode & 0o7777));
                }
                try fsx.setTimes(m.name, .{ .sec = m.mtime, .nsec = 0 });
            },
            .link => {
                try removeNonDir(m.name);
                try fsx.symlink(m.link, m.name);
            },
        }
    }

    /// Sets the recorded directory times, latest first.
    pub fn finish(x: *Extractor) void {
        var i = x.dirs.items.len;
        while (i > 0) {
            i -= 1;
            const d = x.dirs.items[i];
            fsx.setTimes(d.path, .{ .sec = d.mtime, .nsec = 0 }) catch {};
        }
        x.dirs.deinit(diag.gpa);
    }
};

/// Removes an existing non-directory at path (extraction replaces it).
fn removeNonDir(path: []const u8) SysError!void {
    var p = std.mem.trimEnd(u8, path, "/");
    if (p.len == 0) p = path;
    const s = fsx.lstat(p) catch |e| {
        if (e == error.NoEnt) return;
        return e;
    };
    if (!s.isDir()) try fsx.unlink(p);
}

/// Creates path and its missing parents (0777 & ~umask) as Python's
/// os.makedirs(exist_ok=True) does: an existing prefix is skipped, a
/// prefix that is a file makes the next mkdir fail.
fn makeDirs(path: []const u8) SysError!void {
    var i: usize = 0;
    while (true) {
        var j = i;
        while (j < path.len and path[j] == '/') j += 1;
        while (j < path.len and path[j] != '/') j += 1;
        const prefix = path[0..j];
        if (std.mem.trim(u8, path[j..], "/").len == 0) {
            fsx.mkdir(path, 0o777) catch |e| {
                if (!fsx.isDir(path)) return e;
            };
            return;
        }
        if (!exists(prefix)) {
            fsx.mkdir(prefix, 0o777) catch |e| {
                if (!fsx.isDir(prefix) and e != error.Exist) return e;
            };
        }
        i = j;
    }
}

fn exists(path: []const u8) bool {
    _ = fsx.stat(path) catch return false;
    return true;
}
