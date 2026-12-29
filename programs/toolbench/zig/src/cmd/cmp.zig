//! cmp [-s] FILE1 [FILE2] (spec/small.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn readOrNull(op: []const u8) ?[]const u8 {
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return null;
    };
    return data.items;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var silent = false;
    while (o.next("s") catch return 2) |_| silent = true;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    const a_op = ops[0];
    const b_op = if (ops.len > 1) ops[1] else "-";
    const a = readOrNull(a_op) orelse return 2;
    const b = readOrNull(b_op) orelse return 2;
    const n = @min(a.len, b.len);
    if (std.mem.indexOfDiff(u8, a[0..n], b[0..n])) |i| {
        if (!silent) {
            stream.write(a_op);
            stream.byte(' ');
            stream.write(b_op);
            stream.write(" differ: char ");
            stream.writeU64(i + 1);
            stream.write(", line ");
            stream.writeU64(1 + std.mem.count(u8, a[0..i], "\n"));
            stream.byte('\n');
        }
        return 1;
    }
    if (a.len == b.len) return 0;
    if (!silent) {
        const short_op, const short = if (a.len < b.len) .{ a_op, a } else .{ b_op, b };
        var nb: [20]u8 = undefined;
        var lb: [20]u8 = undefined;
        const len_text = std.fmt.bufPrint(&nb, "{d}", .{short.len}) catch unreachable;
        const line_text = std.fmt.bufPrint(&lb, "{d}", .{1 + std.mem.count(u8, short, "\n")}) catch unreachable;
        diag.sayParts(&.{ "EOF on ", short_op, " after byte ", len_text, ", line ", line_text });
    }
    return 1;
}
