//! rmdir [-p] DIR... (spec/full.md section 2).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var parents = false;
    while (o.next("p") catch return 2) |_| parents = true;
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    var status: u8 = 0;
    for (ops) |d| {
        if (!parents) {
            fsx.rmdir(d) catch |e| {
                diag.fileError(d, e);
                status = 2;
            };
            continue;
        }
        var path = std.mem.trimEnd(u8, d, "/");
        if (path.len == 0) path = d;
        while (true) {
            fsx.rmdir(path) catch |e| {
                diag.fileError(path, e);
                status = 2;
                break;
            };
            const i = std.mem.lastIndexOfScalar(u8, path, '/') orelse break;
            path = std.mem.trimEnd(u8, path[0..i], "/");
            if (path.len == 0) break;
        }
    }
    return status;
}
