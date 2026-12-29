//! uniq [-cdu] [FILE] (spec/small.md): groups of adjacent equal lines.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Flags = struct { count: bool = false, dups: bool = false, uniques: bool = false };

fn emit(f: Flags, content: []const u8, n: u64) void {
    if (f.dups and n < 2) return;
    if (f.uniques and n > 1) return;
    if (f.count) {
        stream.writeU64Pad(n, 7);
        stream.byte(' ');
    }
    stream.write(content);
    stream.byte('\n');
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var f = Flags{};
    while (o.next("cdu") catch return 2) |c| switch (c) {
        'c' => f.count = true,
        'd' => f.dups = true,
        'u' => f.uniques = true,
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    const fd = stream.openInput(op) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    defer stream.closeInput(fd);
    var r = lines.Reader.init(fd);
    defer r.deinit();
    var prev: std.ArrayList(u8) = .empty;
    defer prev.deinit(diag.gpa);
    var n: u64 = 0;
    while (r.next() catch |e| {
        diag.fileError(op, e);
        return 2;
    }) |line| {
        const content = lines.content(line);
        if (n > 0 and std.mem.eql(u8, content, prev.items)) {
            n += 1;
            continue;
        }
        if (n > 0) emit(f, prev.items, n);
        prev.clearRetainingCapacity();
        prev.appendSlice(diag.gpa, content) catch diag.oom();
        n = 1;
    }
    if (n > 0) emit(f, prev.items, n);
    return 0;
}
