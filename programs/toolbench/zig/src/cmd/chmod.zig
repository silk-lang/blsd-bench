//! chmod [-R] MODE PATH... (spec/full.md section 2).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");

var status: u8 = 0;

fn one(path: []const u8, s: fsx.Stat, mode: fsx.Mode) void {
    fsx.chmod(path, mode.apply(s.mode & 0o7777, s.isDir())) catch |e| {
        diag.fileError(path, e);
        status = 2;
    };
}

fn below(path: []const u8, mode: fsx.Mode) void {
    var l = fsx.listDir(path) catch |e| {
        diag.fileError(path, e);
        status = 2;
        return;
    };
    defer l.deinit();
    for (l.names.items) |n| {
        const c = fsx.child(path, n);
        defer diag.gpa.free(c);
        const s = fsx.lstat(c) catch |e| {
            diag.fileError(c, e);
            status = 2;
            continue;
        };
        if (s.isLink()) continue;
        one(c, s, mode);
        if (s.isDir()) below(c, mode);
    }
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var rec = false;
    while (o.next("R") catch return 2) |_| rec = true;
    const ops = o.operands();
    if (ops.len < 2) return diag.usageMsg("missing operand");
    const mode = fsx.parseMode(ops[0]) orelse return diag.usage("invalid argument: ", ops[0]);
    for (ops[1..]) |p| {
        const s = fsx.stat(p) catch |e| {
            diag.fileError(p, e);
            status = 2;
            continue;
        };
        one(p, s, mode);
        if (rec and s.isDir()) below(p, mode);
    }
    return status;
}
