//! rev [FILE] (spec/small.md): reverse each line's content, keep its terminator.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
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
    var tmp: std.ArrayList(u8) = .empty;
    defer tmp.deinit(diag.gpa);
    while (r.next() catch |e| {
        diag.fileError(op, e);
        return 2;
    }) |line| {
        tmp.clearRetainingCapacity();
        tmp.appendSlice(diag.gpa, line) catch diag.oom();
        const body = lines.content(tmp.items);
        std.mem.reverse(u8, tmp.items[0..body.len]);
        stream.write(tmp.items);
    }
    return 0;
}
