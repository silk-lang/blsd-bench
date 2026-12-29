//! shuf [-n COUNT] [-s SEED] [-i LO-HI | FILE] (spec/full.md section 6):
//! Fisher-Yates with SplitMix64.
const std = @import("std");
const linux = std.os.linux;
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Rng = struct {
    s: u64,
    fn draw(r: *Rng) u64 {
        r.s +%= 0x9E3779B97F4A7C15;
        var z = (r.s ^ (r.s >> 30)) *% 0xBF58476D1CE4E5B9;
        z = (z ^ (z >> 27)) *% 0x94D049BB133111EB;
        return z ^ (z >> 31);
    }
};

fn shuffle(comptime T: type, items: []T, seed: u64) void {
    var r = Rng{ .s = seed };
    var i = items.len;
    while (i > 1) {
        i -= 1;
        const j = r.draw() % (i + 1);
        std.mem.swap(T, &items[i], &items[j]);
    }
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var count_arg: ?[]const u8 = null;
    var seed_arg: ?[]const u8 = null;
    var range: ?[]const u8 = null;
    while (o.next("n:s:i:") catch return 2) |c| switch (c) {
        'n' => count_arg = o.arg,
        's' => seed_arg = o.arg,
        'i' => range = o.arg,
        else => unreachable,
    };
    const count: ?u64 = if (count_arg) |a| numconv.parseCount(a) orelse return diag.usage("invalid number: ", a) else null;
    var seed: u64 = undefined;
    if (seed_arg) |a| {
        seed = numconv.parseCount(a) orelse return diag.usage("invalid number: ", a);
    } else {
        var ts: linux.timespec = undefined;
        _ = linux.clock_gettime(.REALTIME, &ts);
        seed = @as(u64, @bitCast(@as(i64, ts.sec))) *% 1_000_000_000 +% @as(u64, @intCast(ts.nsec));
    }
    const ops = o.operands();
    const gpa = diag.gpa;
    if (range) |r| {
        const dash = std.mem.indexOfScalar(u8, r, '-');
        const lo = if (dash) |d| numconv.parseCount(r[0..d]) else null;
        const hi = if (dash) |d| numconv.parseCount(r[d + 1 ..]) else null;
        if (lo == null or hi == null or lo.? > hi.?) return diag.usage("invalid argument: ", r);
        if (ops.len > 0) return diag.usage("extra operand: ", ops[0]);
        const n = hi.? - lo.? + 1;
        const items = gpa.alloc(u64, @intCast(n)) catch diag.oom();
        defer gpa.free(items);
        for (items, 0..) |*it, k| it.* = lo.? + k;
        shuffle(u64, items, seed);
        for (items[0..@intCast(@min(n, count orelse n))]) |v| {
            stream.writeU64(v);
            stream.byte('\n');
        }
        return 0;
    }
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var items: std.ArrayList([]const u8) = .empty;
    defer items.deinit(gpa);
    var it = lines.Splitter.init(data.items);
    while (it.next()) |raw| items.append(gpa, lines.content(raw)) catch diag.oom();
    shuffle([]const u8, items.items, seed);
    const n = items.items.len;
    for (items.items[0..@intCast(@min(n, count orelse n))]) |line| {
        stream.write(line);
        stream.byte('\n');
    }
    return 0;
}
