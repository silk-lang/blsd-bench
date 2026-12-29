//! link FILE1 FILE2 (spec/full.md section 2): link(2).
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len < 2) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    fsx.link(ops[0], ops[1]) catch |e| {
        diag.fileError(if (e == error.Exist) ops[1] else ops[0], e);
        return 2;
    };
    return 0;
}
