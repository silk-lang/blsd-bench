//! dirname NAME (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const trimmed = std.mem.trimEnd(u8, ops[0], "/");
    var res: []const u8 = undefined;
    if (ops[0].len > 0 and trimmed.len == 0) {
        res = "/";
    } else if (std.mem.lastIndexOfScalar(u8, trimmed, '/')) |i| {
        res = std.mem.trimEnd(u8, trimmed[0..i], "/");
        if (res.len == 0) res = "/";
    } else {
        res = ".";
    }
    stream.write(res);
    stream.byte('\n');
    return 0;
}
