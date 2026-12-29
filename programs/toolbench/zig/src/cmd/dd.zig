//! dd [OPERAND]... (spec/full.md section 7): block copy with record counts.
const std = @import("std");
const linux = std.os.linux;
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn line(parts: []const []const u8) void {
    var buf: [128]u8 = undefined;
    var n: usize = 0;
    for (parts) |p| {
        @memcpy(buf[n..][0..p.len], p);
        n += p.len;
    }
    buf[n] = '\n';
    _ = diag.writeAll(2, buf[0 .. n + 1]);
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    var iname: ?[]const u8 = null;
    var oname: ?[]const u8 = null;
    var bs: u64 = 512;
    var count: ?u64 = null;
    var skip: u64 = 0;
    var seek: u64 = 0;
    var notrunc = false;
    var ucase = false;
    var lcase = false;
    for (o.operands()) |a| {
        const eq = std.mem.indexOfScalar(u8, a, '=') orelse return diag.usage("invalid argument: ", a);
        const key = a[0..eq];
        const val = a[eq + 1 ..];
        if (std.mem.eql(u8, key, "if")) {
            iname = val;
        } else if (std.mem.eql(u8, key, "of")) {
            oname = val;
        } else if (std.mem.eql(u8, key, "bs")) {
            bs = numconv.parseSize(val) orelse return diag.usage("invalid number: ", val);
            if (bs == 0) return diag.usage("invalid number: ", val);
        } else if (std.mem.eql(u8, key, "count") or std.mem.eql(u8, key, "skip") or std.mem.eql(u8, key, "seek")) {
            const v = numconv.parseCount(val) orelse return diag.usage("invalid number: ", val);
            switch (key[1]) {
                'o' => count = v,
                'k' => skip = v,
                else => seek = v,
            }
        } else if (std.mem.eql(u8, key, "conv")) {
            var nt = false;
            var uc = false;
            var lc = false;
            var it = std.mem.splitScalar(u8, val, ',');
            while (it.next()) |x| {
                if (std.mem.eql(u8, x, "notrunc")) {
                    nt = true;
                } else if (std.mem.eql(u8, x, "ucase")) {
                    uc = true;
                } else if (std.mem.eql(u8, x, "lcase")) {
                    lc = true;
                } else return diag.usage("invalid argument: ", val);
            }
            if (uc and lc) return diag.usageMsg("conflicting options");
            notrunc = nt;
            ucase = uc;
            lcase = lc;
        } else return diag.usage("invalid argument: ", a);
    }
    const gpa = diag.gpa;
    var ifd: linux.fd_t = 0;
    if (iname) |n| ifd = fsx.open(n, .{ .ACCMODE = .RDONLY }, 0) catch |e| {
        diag.fileError(n, e);
        return 2;
    };
    var ofd: linux.fd_t = 1;
    const oshown = oname orelse "-";
    if (oname) |n| ofd = fsx.open(n, .{ .ACCMODE = .WRONLY, .CREAT = true }, 0o666) catch |e| {
        diag.fileError(n, e);
        return 2;
    };
    const off128 = @as(u128, seek) * bs;
    if (off128 > std.math.maxInt(i64)) {
        diag.fileError(oshown, error.Io);
        return 2;
    }
    const off: u64 = @intCast(off128);
    if (off > 0) {
        const rc = linux.lseek(ofd, @intCast(off), linux.SEEK.CUR);
        if (linux.errno(rc) != .SUCCESS) {
            diag.fileError(oshown, diag.fromErrno(linux.errno(rc)));
            return 2;
        }
    }
    if (oname != null and !notrunc) fsx.ftruncate(ofd, off) catch |e| {
        diag.fileError(oshown, e);
        return 2;
    };
    const ishown = iname orelse "-";
    const buf = gpa.alloc(u8, @intCast(bs)) catch diag.oom();
    defer gpa.free(buf);
    var left = @as(u128, skip) * bs;
    while (left > 0) {
        const want: usize = @intCast(@min(left, bs));
        const got = stream.read(ifd, buf[0..want]) catch |e| {
            diag.fileError(ishown, e);
            return 2;
        };
        if (got == 0) break;
        left -= got;
    }
    var full: u64 = 0;
    var part: u64 = 0;
    var total: u64 = 0;
    while (count == null or full + part < count.?) {
        const got = stream.read(ifd, buf) catch |e| {
            diag.fileError(ishown, e);
            return 2;
        };
        if (got == 0) break;
        if (got == bs) full += 1 else part += 1;
        const b = buf[0..got];
        if (ucase) {
            for (b) |*c| c.* = std.ascii.toUpper(c.*);
        } else if (lcase) {
            for (b) |*c| c.* = std.ascii.toLower(c.*);
        }
        fsx.writeAll(ofd, b) catch |e| {
            diag.fileError(oshown, e);
            return 2;
        };
        total += got;
    }
    var fb: [20]u8 = undefined;
    var pb: [20]u8 = undefined;
    var tb: [20]u8 = undefined;
    const f = numconv.formatU64(full, &fb);
    const p = numconv.formatU64(part, &pb);
    line(&.{ f, "+", p, " records in" });
    line(&.{ f, "+", p, " records out" });
    line(&.{ numconv.formatU64(total, &tb), " bytes copied" });
    return 0;
}
