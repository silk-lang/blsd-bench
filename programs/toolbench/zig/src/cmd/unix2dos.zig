//! unix2dos [FILE] (spec/full.md section 7): LF not after CR becomes CR LF.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(diag.gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    const d = data.items;
    for (d, 0..) |c, i| {
        if (c == '\n' and (i == 0 or d[i - 1] != '\r')) stream.byte('\r');
        stream.byte(c);
    }
    return 0;
}
