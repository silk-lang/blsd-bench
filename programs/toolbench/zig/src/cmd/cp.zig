//! cp [-r] [-p] SRC... DEST (spec/full.md section 2).
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var rec = false;
    var keep = false;
    while (o.next("rp") catch return 2) |c| switch (c) {
        'r' => rec = true,
        'p' => keep = true,
        else => unreachable,
    };
    const pairs = fsx.destPairs(o.operands()) orelse return 2;
    var status: u8 = 0;
    for (pairs) |p| {
        if (!fsx.copyEntry(p.src, p.dst, rec, keep)) status = 2;
    }
    return status;
}
