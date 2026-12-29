//! strings [-n MIN] [FILE] (spec/standard.md): runs of printable bytes.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn printable(b: u8) bool {
    return (b >= 0x20 and b <= 0x7e) or b == '\t';
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var min_arg: ?[]const u8 = null;
    while (o.next("n:") catch return 2) |_| min_arg = o.arg;
    var least: u64 = 4;
    if (min_arg) |a| least = numconv.parsePositive(a) orelse return diag.usage("invalid number: ", a);
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    const d = data.items;
    var i: usize = 0;
    while (i < d.len) {
        if (!printable(d[i])) {
            i += 1;
            continue;
        }
        const j = i;
        while (i < d.len and printable(d[i])) i += 1;
        if (i - j >= least) {
            stream.write(d[j..i]);
            stream.byte('\n');
        }
    }
    return 0;
}
