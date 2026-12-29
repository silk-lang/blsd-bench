//! PAM subset reader and writer (spec/m1.md section 1), diagnostics, clock.

const std = @import("std");
const Io = std.Io;
const view = @import("view.zig");

/// Every failure prints its one diagnostic line where it happens and then
/// propagates one of these; `exitCode` maps it to the spec's exit status.
pub const Failure = error{ Usage, Input, Io, Memory, Unsupported, Guard };

pub fn exitCode(e: Failure) u8 {
    return switch (e) {
        error.Usage => 2,
        error.Input => 3,
        error.Io, error.Memory => 4,
        error.Unsupported => 5,
        error.Guard => 6,
    };
}

/// Allocator for every image, table and temporary buffer.
pub const allocator = std.heap.page_allocator;

/// Writes one formatted line to stderr (best effort).
pub fn eprint(io: Io, comptime fmt: []const u8, args: anytype) void {
    var buf: [1024]u8 = undefined;
    var w = Io.File.stderr().writerStreaming(io, &buf);
    w.interface.print(fmt, args) catch return;
    w.interface.flush() catch return;
}

pub fn failUsage(io: Io, msg: []const u8, arg: []const u8) Failure {
    eprint(io, "imgb: error: usage: {s}{s}\n", .{ msg, arg });
    return error.Usage;
}

pub fn failInput(io: Io, path: []const u8, msg: []const u8) Failure {
    eprint(io, "imgb: error: input: {s}: {s}\n", .{ path, msg });
    return error.Input;
}

pub fn failIo(io: Io, path: []const u8, what: []const u8) Failure {
    eprint(io, "imgb: error: io: {s}: {s}\n", .{ path, what });
    return error.Io;
}

pub fn failMemory(io: Io) Failure {
    eprint(io, "imgb: error: memory: out of memory\n", .{});
    return error.Memory;
}

/// CLOCK_MONOTONIC on Linux.
pub fn monotonicNs(io: Io) u64 {
    return @intCast(Io.Clock.awake.now(io).nanoseconds);
}

const ReadError = error{ CannotRead, OutOfMemory };

/// Reads the whole file (a directory fails at open or at the first read).
fn readFile(io: Io, path: []const u8) ReadError![]u8 {
    const file = Io.Dir.cwd().openFile(io, path, .{}) catch return error.CannotRead;
    defer file.close(io);
    var cap: usize = 4096;
    if (file.stat(io)) |st| {
        if (st.kind == .file and st.size > 0) cap = std.math.cast(usize, st.size + 1) orelse return error.OutOfMemory;
    } else |_| {}
    var buf = try allocator.alloc(u8, cap);
    var n: usize = 0;
    while (true) {
        if (n == buf.len) buf = try allocator.realloc(buf, buf.len * 2);
        const r = file.readStreaming(io, &.{buf[n..]}) catch |e| switch (e) {
            error.EndOfStream => break,
            else => {
                allocator.free(buf);
                return error.CannotRead;
            },
        };
        if (r == 0) break;
        n += r;
    }
    return buf[0..n];
}

fn match(d: []const u8, pos: *usize, lit: []const u8) bool {
    if (d.len - pos.* < lit.len or !std.mem.eql(u8, d[pos.*..][0..lit.len], lit)) return false;
    pos.* += lit.len;
    return true;
}

/// Value field: "0" or 1..9 digits without a leading zero, then LF.
fn value(d: []const u8, pos: *usize, out: *u32) bool {
    var p = pos.*;
    const start = p;
    var v: u32 = 0;
    while (p < d.len and d[p] >= '0' and d[p] <= '9') {
        if (p - start >= 9) return false;
        v = v * 10 + (d[p] - '0');
        p += 1;
    }
    const nd = p - start;
    if (nd == 0 or p >= d.len or d[p] != '\n') return false;
    if (nd > 1 and d[start] == '0') return false;
    out.* = v;
    pos.* = p + 1;
    return true;
}

const Header = struct { w: u32, h: u32, off: usize };

/// Returns the header, or the spec message.
fn parse(d: []const u8) union(enum) { ok: Header, bad: []const u8 } {
    var pos: usize = 0;
    var w: u32 = 0;
    var h: u32 = 0;
    if (!match(d, &pos, "P7\n")) return .{ .bad = "not a PAM file" };
    if (!match(d, &pos, "WIDTH ") or !value(d, &pos, &w)) return .{ .bad = "unsupported header" };
    if (!match(d, &pos, "HEIGHT ") or !value(d, &pos, &h)) return .{ .bad = "unsupported header" };
    if (!match(d, &pos, "DEPTH 4\n") or !match(d, &pos, "MAXVAL 255\n") or
        !match(d, &pos, "TUPLTYPE RGB_ALPHA\n") or !match(d, &pos, "ENDHDR\n"))
        return .{ .bad = "unsupported header" };
    if (w == 0 or w > view.max_dim or h == 0 or h > view.max_dim) return .{ .bad = "dimension out of range" };
    if (@as(u64, w) * h > view.max_area) return .{ .bad = "image too large" };
    const n: u64 = @as(u64, w) * h * 4;
    const r: u64 = d.len - pos;
    if (r < n) return .{ .bad = "truncated pixel data" };
    if (r > n) return .{ .bad = "trailing data" };
    return .{ .ok = .{ .w = w, .h = h, .off = pos } };
}

pub const Image = struct {
    /// Whole file as read.
    file: []u8,
    /// Pixels inside `file`.
    view: view.View,
};

/// Reads and validates `path`; on failure writes the diagnostic.
pub fn read(io: Io, path: []const u8) Failure!Image {
    const data = readFile(io, path) catch |e| switch (e) {
        error.CannotRead => return failIo(io, path, "cannot read"),
        error.OutOfMemory => return failMemory(io),
    };
    switch (parse(data)) {
        .bad => |msg| {
            allocator.free(data);
            return failInput(io, path, msg);
        },
        .ok => |hd| return .{
            .file = data,
            .view = .{ .data = data[hd.off..], .width = hd.w, .height = hd.h, .stride = @as(usize, hd.w) * 4 },
        },
    }
}

/// Creates or truncates `path` and writes `a` then `b`.
pub fn writeAll(io: Io, path: []const u8, a: []const u8, b: []const u8) Failure!void {
    const file = Io.Dir.cwd().createFile(io, path, .{}) catch return failIo(io, path, "cannot write");
    defer file.close(io);
    file.writeStreamingAll(io, a) catch return failIo(io, path, "cannot write");
    file.writeStreamingAll(io, b) catch return failIo(io, path, "cannot write");
}

/// The view must be contiguous (stride == width * 4).
pub fn write(io: Io, path: []const u8, v: view.View) Failure!void {
    var hdr: [128]u8 = undefined;
    const h = std.fmt.bufPrint(&hdr, "P7\nWIDTH {d}\nHEIGHT {d}\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", .{ v.width, v.height }) catch unreachable;
    return writeAll(io, path, h, v.data[0 .. @as(usize, v.width) * v.height * 4]);
}
