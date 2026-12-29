//! basename NAME [SUFFIX] (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    const name = ops[0];
    const trimmed = std.mem.trimEnd(u8, name, "/");
    var res: []const u8 = undefined;
    if (name.len == 0) {
        res = "";
    } else if (trimmed.len == 0) {
        res = "/";
    } else {
        res = trimmed[if (std.mem.lastIndexOfScalar(u8, trimmed, '/')) |i| i + 1 else 0..];
        if (ops.len == 2) {
            const sfx = ops[1];
            if (sfx.len > 0 and !std.mem.eql(u8, res, sfx) and std.mem.endsWith(u8, res, sfx)) res = res[0 .. res.len - sfx.len];
        }
    }
    stream.write(res);
    stream.byte('\n');
    return 0;
}
