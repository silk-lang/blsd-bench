//! dos2unix [FILE] (spec/full.md section 7): CR LF becomes LF.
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
    var i: usize = 0;
    while (i < d.len) : (i += 1) {
        if (d[i] == '\r' and i + 1 < d.len and d[i + 1] == '\n') continue;
        stream.byte(d[i]);
    }
    return 0;
}
