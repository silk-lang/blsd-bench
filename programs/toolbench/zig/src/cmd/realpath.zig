//! realpath PATH... (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    var status: u8 = 0;
    var out: std.ArrayList(u8) = .empty;
    for (ops) |op| {
        fsx.realPath(op, &out) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        stream.write(out.items);
        stream.byte('\n');
    }
    return status;
}
