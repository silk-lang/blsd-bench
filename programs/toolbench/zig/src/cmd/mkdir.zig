//! mkdir [-p] [-m MODE] DIR... (spec/full.md section 2).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var parents = false;
    var mode: ?fsx.Mode = null;
    while (o.next("pm:") catch return 2) |c| switch (c) {
        'p' => parents = true,
        'm' => mode = fsx.parseMode(o.arg) orelse return diag.usage("invalid argument: ", o.arg),
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len < 1) return diag.usageMsg("missing operand");
    var status: u8 = 0;
    next: for (ops) |d| {
        if (parents) {
            var i: usize = 1;
            while (i < d.len) : (i += 1) {
                if (d[i] != '/' or d[i - 1] == '/') continue;
                if (std.mem.trim(u8, d[i..], "/").len == 0) continue;
                fsx.mkdir(d[0..i], 0o777) catch |e| {
                    if (e == error.Exist) continue;
                    diag.fileError(d, e);
                    status = 2;
                    continue :next;
                };
            }
        }
        fsx.mkdir(d, 0o777) catch |e| {
            if (parents and e == error.Exist and fsx.isDir(d)) continue;
            diag.fileError(d, e);
            status = 2;
            continue;
        };
        if (mode) |m| fsx.chmod(d, m.apply(0o777, true)) catch |e| {
            diag.fileError(d, e);
            status = 2;
        };
    }
    return status;
}
