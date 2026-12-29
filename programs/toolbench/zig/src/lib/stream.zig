//! Inputs, buffered standard output and whole-file reads. A stdout write
//! failure other than a broken pipe (which kills the process with SIGPIPE)
//! prints "write error" and exits 2.
const std = @import("std");
const linux = std.os.linux;
const diag = @import("diag.zig");

pub const Fd = linux.fd_t;
pub const SysError = diag.SysError;

const out_cap = 65536;
var out_buf: [out_cap]u8 = undefined;
var out_len: usize = 0;

fn drain(bytes: []const u8) void {
    switch (diag.writeAll(1, bytes)) {
        .SUCCESS => return,
        // Only reachable if SIGPIPE is blocked: die by it once it is deliverable.
        .PIPE => _ = linux.kill(linux.getpid(), .PIPE),
        else => diag.say("write error"),
    }
    std.process.exit(2);
}

pub fn flush() void {
    if (out_len > 0) {
        drain(out_buf[0..out_len]);
        out_len = 0;
    }
}

pub fn write(bytes: []const u8) void {
    if (bytes.len >= out_cap) {
        flush();
        drain(bytes);
        return;
    }
    if (out_len + bytes.len > out_cap) flush();
    @memcpy(out_buf[out_len..][0..bytes.len], bytes);
    out_len += bytes.len;
}

pub fn byte(c: u8) void {
    if (out_len == out_cap) flush();
    out_buf[out_len] = c;
    out_len += 1;
}

pub fn writeU64(v: u64) void {
    var tmp: [20]u8 = undefined;
    var i: usize = tmp.len;
    var x = v;
    while (true) {
        i -= 1;
        tmp[i] = @intCast('0' + x % 10);
        x /= 10;
        if (x == 0) break;
    }
    write(tmp[i..]);
}

const spaces_chunk: [64]u8 = @splat(' ');

/// n copies of byte c.
pub fn fill(c: u8, n: u64) void {
    var left = n;
    while (left > 0) : (left -= 1) byte(c);
}

/// n spaces.
pub fn spaces(n: u64) void {
    var left = n;
    while (left > 0) {
        const k: usize = @intCast(@min(left, spaces_chunk.len));
        write(spaces_chunk[0..k]);
        left -= k;
    }
}

/// v right-aligned in width columns (wider numbers in full).
pub fn writeU64Pad(v: u64, width: u64) void {
    var digits: u64 = 1;
    var x = v;
    while (x >= 10) : (x /= 10) digits += 1;
    if (width > digits) spaces(width - digits);
    writeU64(v);
}

/// "-" is standard input (fd 0); anything else is opened read-only.
pub fn openInput(operand: []const u8) SysError!Fd {
    if (std.mem.eql(u8, operand, "-")) return 0;
    const path = diag.gpa.dupeSentinel(u8, operand, 0) catch diag.oom();
    defer diag.gpa.free(path);
    while (true) {
        const rc = linux.open(path, .{ .ACCMODE = .RDONLY, .CLOEXEC = true }, 0);
        switch (linux.errno(rc)) {
            .SUCCESS => return @intCast(rc),
            .INTR => {},
            else => |e| return diag.fromErrno(e),
        }
    }
}

/// Opens path for writing, created with mode 0666 & ~umask; truncated, or appended to.
pub fn openOutput(path: []const u8, append: bool) SysError!Fd {
    const z = diag.gpa.dupeSentinel(u8, path, 0) catch diag.oom();
    defer diag.gpa.free(z);
    const flags: linux.O = .{ .ACCMODE = .WRONLY, .CREAT = true, .TRUNC = !append, .APPEND = append, .CLOEXEC = true };
    while (true) {
        const rc = linux.open(z, flags, 0o666);
        switch (linux.errno(rc)) {
            .SUCCESS => return @intCast(rc),
            .INTR => {},
            else => |e| return diag.fromErrno(e),
        }
    }
}

/// Removes a file this command created (errors are ignored).
pub fn removeOutput(path: []const u8) void {
    const z = diag.gpa.dupeSentinel(u8, path, 0) catch diag.oom();
    defer diag.gpa.free(z);
    _ = linux.unlink(z);
}

/// Unbuffered write of all bytes to fd (not stdout's buffer).
pub fn writeFd(fd: Fd, bytes: []const u8) SysError!void {
    const e = diag.writeAll(fd, bytes);
    if (e != .SUCCESS) return diag.fromErrno(e);
}

/// Closes fd unless it is standard input.
pub fn closeInput(fd: Fd) void {
    if (fd > 0) _ = linux.close(fd);
}

/// read(2) retrying EINTR; 0 at end of input.
pub fn read(fd: Fd, buf: []u8) SysError!usize {
    while (true) {
        const rc = linux.read(fd, buf.ptr, buf.len);
        switch (linux.errno(rc)) {
            .SUCCESS => return rc,
            .INTR => {},
            else => |e| return diag.fromErrno(e),
        }
    }
}

/// Appends everything left on fd to list.
pub fn readAll(fd: Fd, list: *std.ArrayList(u8)) SysError!void {
    while (true) {
        list.ensureUnusedCapacity(diag.gpa, 65536) catch diag.oom();
        const got = try read(fd, list.unusedCapacitySlice());
        if (got == 0) return;
        list.items.len += got;
    }
}

/// Appends the whole contents of operand ("-" is standard input) to list.
pub fn readOperand(operand: []const u8, list: *std.ArrayList(u8)) SysError!void {
    const fd = try openInput(operand);
    defer closeInput(fd);
    try readAll(fd, list);
}
