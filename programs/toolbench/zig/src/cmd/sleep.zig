//! sleep SECONDS (spec/standard.md): digits with an optional fraction of 1-9 digits.
const std = @import("std");
const linux = std.os.linux;
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn digits(s: []const u8, min: usize, max: usize) ?u64 {
    if (s.len < min or s.len > max) return null;
    var v: u64 = 0;
    for (s) |c| {
        if (!std.ascii.isDigit(c)) return null;
        v = v * 10 + (c - '0');
    }
    return v;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const s = ops[0];
    const dot = std.mem.indexOfScalar(u8, s, '.');
    const whole = digits(s[0 .. dot orelse s.len], 1, 18) orelse return diag.usage("invalid number: ", s);
    var nsec: u64 = 0;
    if (dot) |d| {
        const frac = s[d + 1 ..];
        nsec = digits(frac, 1, 9) orelse return diag.usage("invalid number: ", s);
        for (frac.len..9) |_| nsec *= 10;
    }
    stream.flush();
    var req: linux.timespec = .{ .sec = @intCast(@min(whole, std.math.maxInt(isize))), .nsec = @intCast(nsec) };
    while (true) {
        var rem: linux.timespec = undefined;
        switch (linux.errno(linux.nanosleep(&req, &rem))) {
            .INTR => req = rem,
            else => return 0,
        }
    }
}
