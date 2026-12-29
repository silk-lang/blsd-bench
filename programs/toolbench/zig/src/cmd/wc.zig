//! wc [-lwc] [FILE] (spec/m1.md)
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var buf: [65536]u8 = undefined;

fn isSpace(b: u8) bool {
    return switch (b) {
        ' ', '\t', '\n', 0x0b, 0x0c, '\r' => true,
        else => false,
    };
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var want = [3]bool{ false, false, false };
    while (o.next("lwc") catch return 2) |c| switch (c) {
        'l' => want[0] = true,
        'w' => want[1] = true,
        'c' => want[2] = true,
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    if (!want[0] and !want[1] and !want[2]) want = .{ true, true, true };
    const op = if (ops.len > 0) ops[0] else "-";
    const fd = stream.openInput(op) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    defer stream.closeInput(fd);
    var counts = [3]u64{ 0, 0, 0 };
    var inword = false;
    while (true) {
        const got = stream.read(fd, &buf) catch |e| {
            diag.fileError(op, e);
            return 2;
        };
        if (got == 0) break;
        counts[2] += got;
        for (buf[0..got]) |b| {
            if (b == '\n') counts[0] += 1;
            if (isSpace(b)) {
                inword = false;
            } else if (!inword) {
                inword = true;
                counts[1] += 1;
            }
        }
    }
    var first = true;
    var tmp: [20]u8 = undefined;
    for (want, counts) |w, v| {
        if (!w) continue;
        if (!first) stream.byte(' ');
        stream.write(numconv.formatU64(v, &tmp));
        first = false;
    }
    if (ops.len > 0) {
        stream.byte(' ');
        stream.write(op);
    }
    stream.byte('\n');
    return 0;
}
