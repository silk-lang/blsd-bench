//! File status, sorted directory listings, path joining and resolution,
//! file type names and mode strings, mode operands, file system changes,
//! and recursive copy and removal. Symbolic links are followed only by
//! `stat`, `realPath`, `realPathLoose`, `chmod` and `setTimes`.
const std = @import("std");
const linux = std.os.linux;
const diag = @import("diag.zig");

pub const SysError = diag.SysError;

pub const Stat = struct {
    mode: u32,
    size: u64,
    nlink: u64,
    /// Modification time, whole seconds truncated toward zero.
    mtime: i64,
    /// Exact modification time (seconds rounded down, nanoseconds).
    mtime_exact: Time,
    dev: u64,
    ino: u64,

    pub fn isDir(s: Stat) bool {
        return s.mode & linux.S.IFMT == linux.S.IFDIR;
    }
    pub fn isReg(s: Stat) bool {
        return s.mode & linux.S.IFMT == linux.S.IFREG;
    }
    pub fn isLink(s: Stat) bool {
        return s.mode & linux.S.IFMT == linux.S.IFLNK;
    }
    pub fn isFifo(s: Stat) bool {
        return s.mode & linux.S.IFMT == linux.S.IFIFO;
    }

    /// `regular file`, `directory`, `symbolic link`, `fifo` or `other`.
    pub fn typeName(s: Stat) []const u8 {
        if (s.isReg()) return "regular file";
        if (s.isDir()) return "directory";
        if (s.isLink()) return "symbolic link";
        if (s.isFifo()) return "fifo";
        return "other";
    }

    /// Type letter and rwxrwxrwx (setuid/setgid/sticky not shown).
    pub fn modeString(s: Stat) [10]u8 {
        return modeStringOf(s.mode);
    }
};

/// The `ls -l` style mode string of a st_mode value.
pub fn modeStringOf(mode: u32) [10]u8 {
    var out: [10]u8 = undefined;
    out[0] = switch (mode & linux.S.IFMT) {
        linux.S.IFREG => '-',
        linux.S.IFDIR => 'd',
        linux.S.IFLNK => 'l',
        linux.S.IFIFO => 'p',
        else => '?',
    };
    for ("rwxrwxrwx", 0..) |c, i| out[1 + i] = if (mode & (@as(u32, 0o400) >> @intCast(i)) != 0) c else '-';
    return out;
}

/// A NUL-terminated copy of path in buf; paths too long for the kernel are
/// reported as it would (ENAMETOOLONG, mapped to Input/output error).
fn toZ(path: []const u8, buf: *[4096]u8) SysError![:0]const u8 {
    if (path.len >= buf.len) return error.Io;
    @memcpy(buf[0..path.len], path);
    buf[path.len] = 0;
    return buf[0..path.len :0];
}

fn statxAt(dirfd: linux.fd_t, z: [*:0]const u8, flags: u32) SysError!Stat {
    var sx: linux.Statx = undefined;
    const mask: linux.STATX = .{ .TYPE = true, .MODE = true, .NLINK = true, .MTIME = true, .SIZE = true, .INO = true };
    switch (linux.errno(linux.statx(dirfd, z, flags, mask, &sx))) {
        .SUCCESS => {},
        else => |e| return diag.fromErrno(e),
    }
    var sec = sx.mtime.sec;
    if (sec < 0 and sx.mtime.nsec > 0) sec += 1;
    return .{
        .mode = sx.mode,
        .size = sx.size,
        .nlink = sx.nlink,
        .mtime = sec,
        .mtime_exact = .{ .sec = sx.mtime.sec, .nsec = sx.mtime.nsec },
        .dev = @as(u64, sx.dev_major) << 32 | sx.dev_minor,
        .ino = sx.ino,
    };
}

fn statx(path: []const u8, flags: u32) SysError!Stat {
    var zbuf: [4096]u8 = undefined;
    const z = try toZ(path, &zbuf);
    return statxAt(linux.AT.FDCWD, z, flags);
}

/// Status of an open file.
pub fn fstat(fd: linux.fd_t) SysError!Stat {
    return statxAt(fd, "", linux.AT.EMPTY_PATH);
}

/// True when path names a directory (symbolic links followed).
pub fn isDir(path: []const u8) bool {
    const s = stat(path) catch return false;
    return s.isDir();
}

/// True when path names something (a dangling symbolic link counts).
pub fn exists(path: []const u8) bool {
    _ = lstat(path) catch return false;
    return true;
}

/// Status of path itself (a symbolic link is not followed).
pub fn lstat(path: []const u8) SysError!Stat {
    return statx(path, linux.AT.SYMLINK_NOFOLLOW);
}

/// Status of the file path refers to (symbolic links followed).
pub fn stat(path: []const u8) SysError!Stat {
    return statx(path, 0);
}

/// Appends the target of the symbolic link path to out.
pub fn readLink(path: []const u8, out: *std.ArrayList(u8)) SysError!void {
    var zbuf: [4096]u8 = undefined;
    const z = try toZ(path, &zbuf);
    var cap: usize = 256;
    while (true) {
        out.ensureUnusedCapacity(diag.gpa, cap) catch diag.oom();
        const room = out.unusedCapacitySlice();
        const rc = linux.readlink(z, room.ptr, room.len);
        switch (linux.errno(rc)) {
            .SUCCESS => {},
            else => |e| return diag.fromErrno(e),
        }
        if (rc < room.len) {
            out.items.len += rc;
            return;
        }
        cap = room.len * 2;
    }
}

/// Entry names of a directory (without `.` and `..`), sorted by unsigned bytes.
pub const Listing = struct {
    blob: std.ArrayList(u8) = .empty,
    names: std.ArrayList([]const u8) = .empty,

    pub fn deinit(self: *Listing) void {
        self.blob.deinit(diag.gpa);
        self.names.deinit(diag.gpa);
    }
};

fn nameLess(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.order(u8, a, b) == .lt;
}

pub fn listDir(path: []const u8) SysError!Listing {
    var zbuf: [4096]u8 = undefined;
    const z = try toZ(path, &zbuf);
    const rc = linux.open(z, .{ .ACCMODE = .RDONLY, .DIRECTORY = true, .CLOEXEC = true }, 0);
    switch (linux.errno(rc)) {
        .SUCCESS => {},
        else => |e| return diag.fromErrno(e),
    }
    const fd: linux.fd_t = @intCast(rc);
    defer _ = linux.close(fd);
    var l: Listing = .{};
    errdefer l.deinit();
    var ends: std.ArrayList(usize) = .empty;
    defer ends.deinit(diag.gpa);
    var buf: [16384]u8 align(8) = undefined;
    while (true) {
        const n = linux.getdents64(fd, &buf, buf.len);
        switch (linux.errno(n)) {
            .SUCCESS => {},
            .INTR => continue,
            else => |e| return diag.fromErrno(e),
        }
        if (n == 0) break;
        var off: usize = 0;
        while (off < n) {
            const reclen = std.mem.readInt(u16, buf[off + 16 ..][0..2], .little);
            const name = std.mem.sliceTo(buf[off + 19 .. off + reclen], 0);
            off += reclen;
            if (std.mem.eql(u8, name, ".") or std.mem.eql(u8, name, "..")) continue;
            l.blob.appendSlice(diag.gpa, name) catch diag.oom();
            ends.append(diag.gpa, l.blob.items.len) catch diag.oom();
        }
    }
    var start: usize = 0;
    for (ends.items) |end| {
        l.names.append(diag.gpa, l.blob.items[start..end]) catch diag.oom();
        start = end;
    }
    std.sort.pdq([]const u8, l.names.items, {}, nameLess);
    return l;
}

/// Appends `/` (unless path already ends with one) and name to path;
/// returns the previous length, for `path.shrinkRetainingCapacity`.
pub fn pushChild(path: *std.ArrayList(u8), name: []const u8) usize {
    const old = path.items.len;
    if (old == 0 or path.items[old - 1] != '/') path.append(diag.gpa, '/') catch diag.oom();
    path.appendSlice(diag.gpa, name) catch diag.oom();
    return old;
}

fn popComponent(out: *std.ArrayList(u8)) void {
    const i = std.mem.lastIndexOfScalar(u8, out.items, '/').?;
    out.shrinkRetainingCapacity(if (i == 0) 1 else i);
}

/// The canonical absolute path of path: every component must exist,
/// symbolic links are resolved, `.` is dropped and `..` removes the
/// previous resolved component; a non-directory followed by any further
/// component, or by a trailing slash, is ENOTDIR.
pub fn realPath(path: []const u8, out: *std.ArrayList(u8)) SysError!void {
    const gpa = diag.gpa;
    if (path.len == 0) return error.NoEnt;
    out.clearRetainingCapacity();
    if (path[0] == '/') {
        out.append(gpa, '/') catch diag.oom();
    } else {
        out.ensureUnusedCapacity(gpa, 4096) catch diag.oom();
        const rc = linux.getcwd(out.unusedCapacitySlice().ptr, 4096);
        switch (linux.errno(rc)) {
            .SUCCESS => {},
            else => |e| return diag.fromErrno(e),
        }
        out.items.len = std.mem.indexOfScalar(u8, out.unusedCapacitySlice(), 0).?;
    }
    // Components still to resolve, as a stack of byte strings (last = next).
    var pending: std.ArrayList([]u8) = .empty;
    defer {
        for (pending.items) |p| gpa.free(p);
        pending.deinit(gpa);
    }
    const pushPath = struct {
        fn f(stack: *std.ArrayList([]u8), p: []const u8) void {
            var it = std.mem.splitBackwardsScalar(u8, p, '/');
            while (it.next()) |c| {
                if (c.len == 0) continue;
                stack.append(diag.gpa, diag.gpa.dupe(u8, c) catch diag.oom()) catch diag.oom();
            }
        }
    }.f;
    pushPath(&pending, path);
    var links: usize = 0;
    var target: std.ArrayList(u8) = .empty;
    defer target.deinit(gpa);
    while (pending.pop()) |comp| {
        defer gpa.free(comp);
        if (std.mem.eql(u8, comp, ".")) continue;
        if (std.mem.eql(u8, comp, "..")) {
            popComponent(out);
            continue;
        }
        const old = pushChild(out, comp);
        const s = try lstat(out.items);
        if (!s.isLink()) {
            // A non-directory cannot be followed by more components, not even `.` or `..`.
            if (!s.isDir() and pending.items.len > 0) return error.NotDir;
            continue;
        }
        links += 1;
        if (links > 40) return error.Io;
        target.clearRetainingCapacity();
        try readLink(out.items, &target);
        out.shrinkRetainingCapacity(old);
        if (target.items.len > 0 and target.items[0] == '/') out.shrinkRetainingCapacity(1);
        pushPath(&pending, target.items);
    }
    if (path[path.len - 1] == '/') {
        const s = stat(out.items) catch return error.NotDir;
        if (!s.isDir()) return error.NotDir;
    }
}

// ---------------------------------------------------------------- loose resolution

/// The canonical absolute path of path as far as it exists (Python's
/// non-strict realpath): links are resolved, components that cannot be
/// examined are kept as written, `..` removes the previous component.
pub fn realPathLoose(path: []const u8, out: *std.ArrayList(u8)) void {
    const gpa = diag.gpa;
    out.clearRetainingCapacity();
    if (path.len > 0 and path[0] == '/') {
        out.append(gpa, '/') catch diag.oom();
    } else {
        getcwd(out) catch out.append(gpa, '/') catch diag.oom();
    }
    var pending: std.ArrayList([]u8) = .empty;
    defer {
        for (pending.items) |p| gpa.free(p);
        pending.deinit(gpa);
    }
    pushComponents(&pending, path);
    var links: usize = 0;
    var target: std.ArrayList(u8) = .empty;
    defer target.deinit(gpa);
    while (pending.pop()) |comp| {
        defer gpa.free(comp);
        if (std.mem.eql(u8, comp, ".")) continue;
        if (std.mem.eql(u8, comp, "..")) {
            popComponent(out);
            continue;
        }
        const old = pushChild(out, comp);
        const s = lstat(out.items) catch continue;
        if (!s.isLink() or links >= 40) continue;
        target.clearRetainingCapacity();
        readLink(out.items, &target) catch continue;
        links += 1;
        out.shrinkRetainingCapacity(old);
        if (target.items.len > 0 and target.items[0] == '/') out.shrinkRetainingCapacity(1);
        pushComponents(&pending, target.items);
    }
}

fn pushComponents(stack: *std.ArrayList([]u8), p: []const u8) void {
    var it = std.mem.splitBackwardsScalar(u8, p, '/');
    while (it.next()) |c| {
        if (c.len == 0) continue;
        stack.append(diag.gpa, diag.gpa.dupe(u8, c) catch diag.oom()) catch diag.oom();
    }
}

// ---------------------------------------------------------------- changes

pub const Time = struct { sec: i64, nsec: u32 };

fn check(rc: usize) SysError!void {
    switch (linux.errno(rc)) {
        .SUCCESS => {},
        else => |e| return diag.fromErrno(e),
    }
}

/// The process's current directory (`getcwd`), replacing out's contents.
pub fn getcwd(out: *std.ArrayList(u8)) SysError!void {
    var cap: usize = 4096;
    while (true) {
        out.clearRetainingCapacity();
        out.ensureUnusedCapacity(diag.gpa, cap) catch diag.oom();
        const room = out.unusedCapacitySlice();
        const rc = linux.getcwd(room.ptr, room.len);
        switch (linux.errno(rc)) {
            .SUCCESS => {
                out.items.len = std.mem.indexOfScalar(u8, room, 0).?;
                return;
            },
            .RANGE => cap *= 2,
            else => |e| return diag.fromErrno(e),
        }
    }
}

pub fn chdir(path: []const u8) SysError!void {
    var zbuf: [4096]u8 = undefined;
    try check(linux.chdir(try toZ(path, &zbuf)));
}

/// mkdir(2): mode is reduced by the umask.
pub fn mkdir(path: []const u8, mode: u32) SysError!void {
    var zbuf: [4096]u8 = undefined;
    try check(linux.mkdir(try toZ(path, &zbuf), mode));
}

pub fn rmdir(path: []const u8) SysError!void {
    var zbuf: [4096]u8 = undefined;
    try check(linux.rmdir(try toZ(path, &zbuf)));
}

pub fn unlink(path: []const u8) SysError!void {
    var zbuf: [4096]u8 = undefined;
    try check(linux.unlink(try toZ(path, &zbuf)));
}

pub const RenameError = SysError || error{CrossDevice};

pub fn rename(old: []const u8, new: []const u8) RenameError!void {
    var a: [4096]u8 = undefined;
    var b: [4096]u8 = undefined;
    const rc = linux.rename(try toZ(old, &a), try toZ(new, &b));
    switch (linux.errno(rc)) {
        .SUCCESS => {},
        .XDEV => return error.CrossDevice,
        else => |e| return diag.fromErrno(e),
    }
}

/// A hard link new to old (old itself when it is a symbolic link).
pub fn link(old: []const u8, new: []const u8) SysError!void {
    var a: [4096]u8 = undefined;
    var b: [4096]u8 = undefined;
    try check(linux.linkat(linux.AT.FDCWD, try toZ(old, &a), linux.AT.FDCWD, try toZ(new, &b), 0));
}

/// A symbolic link at path whose text is target.
pub fn symlink(target: []const u8, path: []const u8) SysError!void {
    var a: [4096]u8 = undefined;
    var b: [4096]u8 = undefined;
    try check(linux.symlink(try toZ(target, &a), try toZ(path, &b)));
}

/// A fifo at path; mode is reduced by the umask.
pub fn mkfifo(path: []const u8, mode: u32) SysError!void {
    var zbuf: [4096]u8 = undefined;
    try check(linux.mknodat(linux.AT.FDCWD, try toZ(path, &zbuf), linux.S.IFIFO | mode, 0));
}

/// chmod(2) (follows symbolic links); mode is used exactly.
pub fn chmod(path: []const u8, mode: u32) SysError!void {
    var zbuf: [4096]u8 = undefined;
    try check(linux.fchmodat(linux.AT.FDCWD, try toZ(path, &zbuf), mode));
}

/// Sets access and modification time of path (links followed) to t, or to now.
pub fn setTimes(path: []const u8, t: ?Time) SysError!void {
    var zbuf: [4096]u8 = undefined;
    const z = try toZ(path, &zbuf);
    if (t) |v| {
        const ts = linux.timespec{ .sec = v.sec, .nsec = v.nsec };
        try check(linux.utimensat(linux.AT.FDCWD, z, &.{ ts, ts }, 0));
    } else {
        try check(linux.utimensat(linux.AT.FDCWD, z, null, 0));
    }
}

/// open(2) with the given flags (CLOEXEC added) and creation mode.
pub fn open(path: []const u8, flags: linux.O, mode: u32) SysError!linux.fd_t {
    var zbuf: [4096]u8 = undefined;
    const z = try toZ(path, &zbuf);
    var f = flags;
    f.CLOEXEC = true;
    while (true) {
        const rc = linux.open(z, f, mode);
        switch (linux.errno(rc)) {
            .SUCCESS => return @intCast(rc),
            .INTR => {},
            else => |e| return diag.fromErrno(e),
        }
    }
}

pub fn close(fd: linux.fd_t) void {
    _ = linux.close(fd);
}

pub fn ftruncate(fd: linux.fd_t, len: u64) SysError!void {
    if (len > std.math.maxInt(i64)) return error.Io;
    try check(linux.ftruncate(fd, @intCast(len)));
}

pub fn fchmod(fd: linux.fd_t, mode: u32) SysError!void {
    try check(linux.fchmod(fd, mode));
}

/// write(2) of all of bytes to fd.
pub fn writeAll(fd: linux.fd_t, bytes: []const u8) SysError!void {
    const e = diag.writeAll(fd, bytes);
    if (e != .SUCCESS) return diag.fromErrno(e);
}

/// Appends the whole contents of the file at path to out.
pub fn readFile(path: []const u8, out: *std.ArrayList(u8)) SysError!void {
    const fd = try open(path, .{ .ACCMODE = .RDONLY }, 0);
    defer close(fd);
    while (true) {
        out.ensureUnusedCapacity(diag.gpa, 65536) catch diag.oom();
        const room = out.unusedCapacitySlice();
        const rc = linux.read(fd, room.ptr, room.len);
        switch (linux.errno(rc)) {
            .SUCCESS => {
                if (rc == 0) return;
                out.items.len += rc;
            },
            .INTR => {},
            else => |e| return diag.fromErrno(e),
        }
    }
}

/// Creates or truncates path (mode 0666 & ~umask) and writes data;
/// failures are reported as `path: REASON`. True on success.
pub fn putFile(path: []const u8, data: []const u8) bool {
    const fd = open(path, .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = true }, 0o666) catch |e| {
        diag.fileError(path, e);
        return false;
    };
    defer close(fd);
    writeAll(fd, data) catch |e| {
        diag.fileError(path, e);
        return false;
    };
    return true;
}

// ---------------------------------------------------------------- mode operands

/// A parsed mode operand (spec/full.md section 1).
pub const Mode = struct {
    text: []const u8,
    octal: ?u32,

    /// The new mode for a file whose permission bits (with special bits) are cur.
    pub fn apply(m: Mode, cur: u32, is_dir: bool) u32 {
        if (m.octal) |v| return v;
        var r = cur;
        var it = std.mem.splitScalar(u8, m.text, ',');
        while (it.next()) |cl| {
            var i: usize = 0;
            var who: u32 = 0;
            while (i < cl.len) : (i += 1) {
                who |= switch (cl[i]) {
                    'u' => 0o700,
                    'g' => 0o070,
                    'o' => 0o007,
                    'a' => 0o777,
                    else => break,
                };
            }
            if (who == 0) who = 0o777;
            const op = cl[i];
            var bits: u32 = 0;
            for (cl[i + 1 ..]) |c| bits |= switch (c) {
                'r' => 0o444,
                'w' => 0o222,
                'x' => 0o111,
                else => if (is_dir or r & 0o111 != 0) @as(u32, 0o111) else 0,
            };
            bits &= who;
            switch (op) {
                '+' => r |= bits,
                '-' => r &= ~bits,
                else => r = (r & ~who) | bits,
            }
        }
        return r;
    }
};

/// Parses a mode operand; null when it is invalid.
pub fn parseMode(s: []const u8) ?Mode {
    if (s.len >= 1 and s.len <= 4) {
        var v: u32 = 0;
        for (s) |c| {
            if (c < '0' or c > '7') break;
            v = v * 8 + (c - '0');
        } else return .{ .text = s, .octal = v };
    }
    var it = std.mem.splitScalar(u8, s, ',');
    while (it.next()) |cl| {
        var i: usize = 0;
        while (i < cl.len and std.mem.indexOfScalar(u8, "ugoa", cl[i]) != null) i += 1;
        if (i >= cl.len or std.mem.indexOfScalar(u8, "+-=", cl[i]) == null) return null;
        for (cl[i + 1 ..]) |c| if (std.mem.indexOfScalar(u8, "rwxX", c) == null) return null;
    }
    return .{ .text = s, .octal = null };
}

// ---------------------------------------------------------------- recursive copy and removal

fn ioError() SysError {
    return error.Io;
}

/// Removes the directory tree at path depth first without following links
/// (rm -r); with force, vanished entries are not reported. Returns false
/// when anything was reported.
pub fn removeTree(path: []const u8, force: bool) bool {
    var l = listDir(path) catch |e| {
        diag.fileError(path, e);
        return false;
    };
    defer l.deinit();
    var ok = true;
    var c: std.ArrayList(u8) = .empty;
    defer c.deinit(diag.gpa);
    for (l.names.items) |n| {
        c.clearRetainingCapacity();
        c.appendSlice(diag.gpa, path) catch diag.oom();
        _ = pushChild(&c, n);
        const s = lstat(c.items) catch |e| {
            if (!(force and e == error.NoEnt)) {
                diag.fileError(c.items, e);
                ok = false;
            }
            continue;
        };
        if (s.isDir()) {
            ok = removeTree(c.items, force) and ok;
        } else {
            unlink(c.items) catch |e| {
                diag.fileError(c.items, e);
                ok = false;
            };
        }
    }
    rmdir(path) catch |e| {
        if (ok) diag.fileError(path, e);
        return false;
    };
    return ok;
}

fn setAttrs(dst: []const u8, s: Stat) bool {
    chmod(dst, s.mode & 0o7777) catch |e| {
        diag.fileError(dst, e);
        return false;
    };
    setTimes(dst, s.mtime_exact) catch |e| {
        diag.fileError(dst, e);
        return false;
    };
    return true;
}

/// Copies src to dst as cp does (spec/full.md): rec is -r, keep is -p.
/// Failures are reported; returns false when anything was reported.
pub fn copyEntry(src: []const u8, dst: []const u8, rec: bool, keep: bool) bool {
    const gpa = diag.gpa;
    const s = (if (rec) lstat(src) else stat(src)) catch |e| {
        diag.fileError(src, e);
        return false;
    };
    if (s.isDir()) {
        if (!rec) {
            diag.fileError(src, error.IsDir);
            return false;
        }
        var rs: std.ArrayList(u8) = .empty;
        defer rs.deinit(gpa);
        var rd: std.ArrayList(u8) = .empty;
        defer rd.deinit(gpa);
        realPathLoose(src, &rs);
        realPathLoose(dst, &rd);
        const base = std.mem.trimEnd(u8, rs.items, "/");
        if (std.mem.eql(u8, rd.items, rs.items) or
            (rd.items.len > base.len and std.mem.startsWith(u8, rd.items, base) and rd.items[base.len] == '/'))
        {
            diag.fileMsg(src, "cannot copy a directory into itself");
            return false;
        }
        mkdir(dst, s.mode & 0o777) catch |e| {
            if (!(e == error.Exist and isDir(dst))) {
                diag.fileError(dst, e);
                return false;
            }
        };
        var ok = true;
        if (listDir(src)) |l0| {
            var l = l0;
            defer l.deinit();
            var cs: std.ArrayList(u8) = .empty;
            defer cs.deinit(gpa);
            var cd: std.ArrayList(u8) = .empty;
            defer cd.deinit(gpa);
            for (l.names.items) |n| {
                cs.clearRetainingCapacity();
                cs.appendSlice(gpa, src) catch diag.oom();
                _ = pushChild(&cs, n);
                cd.clearRetainingCapacity();
                cd.appendSlice(gpa, dst) catch diag.oom();
                _ = pushChild(&cd, n);
                ok = copyEntry(cs.items, cd.items, rec, keep) and ok;
            }
        } else |e| {
            diag.fileError(src, e);
            ok = false;
        }
        if (keep) ok = setAttrs(dst, s) and ok;
        return ok;
    }
    if (s.isReg()) {
        if (stat(dst)) |d| {
            if (d.dev == s.dev and d.ino == s.ino) {
                diag.fileMsg(src, "same file");
                return false;
            }
        } else |_| {}
        var data: std.ArrayList(u8) = .empty;
        defer data.deinit(gpa);
        readFile(src, &data) catch |e| {
            diag.fileError(src, e);
            return false;
        };
        if (!putFile(dst, data.items)) return false;
        return if (keep) setAttrs(dst, s) else true;
    }
    if (rec and s.isLink()) {
        var t: std.ArrayList(u8) = .empty;
        defer t.deinit(gpa);
        readLink(src, &t) catch |e| {
            diag.fileError(dst, e);
            return false;
        };
        symlink(t.items, dst) catch |e| {
            diag.fileError(dst, e);
            return false;
        };
        return true;
    }
    if (rec and s.isFifo()) {
        mkfifo(dst, 0o666) catch |e| {
            diag.fileError(dst, e);
            return false;
        };
        return if (keep) setAttrs(dst, s) else true;
    }
    diag.fileError(src, ioError());
    return false;
}

// ---------------------------------------------------------------- destinations

/// The last component of path (trailing slashes ignored; `/` for a path of
/// slashes only, empty for an empty path).
pub fn lastComponent(path: []const u8) []const u8 {
    const s = std.mem.trimEnd(u8, path, "/");
    if (s.len == 0) return if (path.len > 0) "/" else "";
    const i = std.mem.lastIndexOfScalar(u8, s, '/') orelse return s;
    return s[i + 1 ..];
}

/// parent + `/` + name (no slash added when parent ends with one), allocated.
pub fn child(parent: []const u8, name: []const u8) []u8 {
    var l: std.ArrayList(u8) = .empty;
    l.appendSlice(diag.gpa, parent) catch diag.oom();
    _ = pushChild(&l, name);
    return l.toOwnedSlice(diag.gpa) catch diag.oom();
}

pub const Pair = struct { src: []const u8, dst: []const u8 };

/// Destination rules (spec/full.md section 1) for operands SRC... DEST.
/// Prints the usage or `DEST: Not a directory` diagnostic and returns null
/// when they do not apply (the command exits 2).
pub fn destPairs(ops: []const []const u8) ?[]Pair {
    if (ops.len < 2) {
        _ = diag.usageMsg("missing operand");
        return null;
    }
    const dest = ops[ops.len - 1];
    const srcs = ops[0 .. ops.len - 1];
    const pairs = diag.gpa.alloc(Pair, srcs.len) catch diag.oom();
    if (isDir(dest)) {
        for (srcs, pairs) |s, *p| p.* = .{ .src = s, .dst = child(dest, lastComponent(s)) };
        return pairs;
    }
    if (srcs.len > 1) {
        diag.fileError(dest, error.NotDir);
        return null;
    }
    pairs[0] = .{ .src = srcs[0], .dst = dest };
    return pairs;
}
