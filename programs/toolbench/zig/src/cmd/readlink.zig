//! readlink PATH... (spec/standard.md): failures only set status 1.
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
    var target: std.ArrayList(u8) = .empty;
    for (ops) |op| {
        target.clearRetainingCapacity();
        fsx.readLink(op, &target) catch {
            status = 1;
            continue;
        };
        stream.write(target.items);
        stream.byte('\n');
    }
    return status;
}
