//! ln [-s] [-f] TARGET... [DEST] (spec/full.md section 2).
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var soft = false;
    var force = false;
    while (o.next("sf") catch return 2) |c| switch (c) {
        's' => soft = true,
        'f' => force = true,
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len == 0) return diag.usageMsg("missing operand");
    var one = [1]fsx.Pair{.{ .src = ops[0], .dst = fsx.lastComponent(ops[0]) }};
    const pairs: []fsx.Pair = if (ops.len == 1) &one else fsx.destPairs(ops) orelse return 2;
    var status: u8 = 0;
    for (pairs) |p| {
        if (force) {
            if (fsx.lstat(p.dst)) |s| {
                if (s.isDir()) {
                    diag.fileError(p.dst, error.IsDir);
                    status = 2;
                    continue;
                }
                fsx.unlink(p.dst) catch |e| {
                    diag.fileError(p.dst, e);
                    status = 2;
                    continue;
                };
            } else |_| {}
        }
        const r = if (soft) fsx.symlink(p.src, p.dst) else fsx.link(p.src, p.dst);
        r catch |e| {
            diag.fileError(if (soft or e == error.Exist) p.dst else p.src, e);
            status = 2;
        };
    }
    return status;
}
