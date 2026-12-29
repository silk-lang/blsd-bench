//! sum [-r | -s] [FILE]... (spec/full.md section 4): BSD or System V checksum.
const diag = @import("../lib/diag.zig");
const digest = @import("../lib/digest.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var buf: [65536]u8 = undefined;

const Sums = struct { bsd: digest.BsdSum = .{}, sysv: digest.SysvSum = .{} };

fn sumOf(op: []const u8, sysv: bool) stream.SysError!Sums {
    const fd = try stream.openInput(op);
    defer stream.closeInput(fd);
    var s = Sums{};
    while (true) {
        const got = try stream.read(fd, &buf);
        if (got == 0) return s;
        if (sysv) s.sysv.update(buf[0..got]) else s.bsd.update(buf[0..got]);
    }
}

fn zeroPad(v: u64, width: usize) void {
    var b: [20]u8 = undefined;
    const d = numconv.formatU64(v, &b);
    if (d.len < width) stream.fill('0', width - d.len);
    stream.write(d);
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var r = false;
    var s = false;
    while (o.next("rs") catch return 2) |c| switch (c) {
        'r' => r = true,
        's' => s = true,
        else => unreachable,
    };
    if (r and s) return diag.usageMsg("conflicting options");
    const named = o.operands().len > 0;
    const ops: []const []const u8 = if (named) o.operands() else &.{"-"};
    var status: u8 = 0;
    for (ops) |op| {
        const v = sumOf(op, s) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        if (s) {
            stream.writeU64(v.sysv.final());
            stream.byte(' ');
            stream.writeU64((v.sysv.len + 511) / 512);
        } else {
            zeroPad(v.bsd.c, 5);
            stream.byte(' ');
            stream.writeU64Pad((v.bsd.len + 1023) / 1024, 5);
        }
        if (named) {
            stream.byte(' ');
            stream.write(op);
        }
        stream.byte('\n');
    }
    return status;
}
