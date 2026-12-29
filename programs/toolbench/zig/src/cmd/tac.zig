//! tac [FILE] (spec/standard.md): lines in reverse order, terminators as read.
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
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var starts: std.ArrayList(usize) = .empty;
    var it = lines.Splitter.init(data.items);
    while (it.next()) |_| starts.append(diag.gpa, it.pos) catch diag.oom();
    var end = data.items.len;
    var k = starts.items.len;
    while (k > 0) {
        k -= 1;
        const start = if (k == 0) 0 else starts.items[k - 1];
        stream.write(data.items[start..end]);
        end = start;
    }
    return 0;
}
