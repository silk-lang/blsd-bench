//! rm [-r] [-f] PATH... (spec/full.md section 2).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var rec = false;
    var force = false;
    while (o.next("rf") catch return 2) |c| switch (c) {
        'r' => rec = true,
        'f' => force = true,
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len == 0 and !force) return diag.usageMsg("missing operand");
    var status: u8 = 0;
    for (ops) |p| {
        if (p.len > 0) {
            const last = fsx.lastComponent(p);
            if (std.mem.trim(u8, p, "/").len == 0 or std.mem.eql(u8, last, ".") or std.mem.eql(u8, last, "..")) {
                diag.fileMsg(p, "refusing to remove");
                status = 2;
                continue;
            }
        }
        const s = fsx.lstat(p) catch |e| {
            if (!(force and e == error.NoEnt)) {
                diag.fileError(p, e);
                status = 2;
            }
            continue;
        };
        if (s.isDir()) {
            if (!rec) {
                diag.fileError(p, error.IsDir);
                status = 2;
                continue;
            }
            if (!fsx.removeTree(p, force)) status = 2;
            continue;
        }
        fsx.unlink(p) catch |e| {
            diag.fileError(p, e);
            status = 2;
        };
    }
    return status;
}
