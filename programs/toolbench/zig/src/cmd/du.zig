//! du [-a] [-s] [PATH]... (spec/standard.md): apparent sizes, post-order.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var all = false;
var summary = false;
var status: u8 = 0;

fn put(size: u64, path: []const u8) void {
    stream.writeU64(size);
    stream.byte('\t');
    stream.write(path);
    stream.byte('\n');
}

fn walk(path: *std.ArrayList(u8), s: fsx.Stat, top: bool) u64 {
    if (!s.isDir()) {
        const size = if (s.isReg() or s.isLink()) s.size else 0;
        if (top or all) put(size, path.items);
        return size;
    }
    var total: u64 = 0;
    if (fsx.listDir(path.items)) |listing| {
        var l = listing;
        defer l.deinit();
        for (l.names.items) |n| {
            const old = fsx.pushChild(path, n);
            defer path.shrinkRetainingCapacity(old);
            const cs = fsx.lstat(path.items) catch |e| {
                diag.fileError(path.items, e);
                status = 2;
                continue;
            };
            total += walk(path, cs, false);
        }
    } else |e| {
        diag.fileError(path.items, e);
        status = 2;
    }
    if (top or !summary) put(total, path.items);
    return total;
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    while (o.next("as") catch return 2) |c| switch (c) {
        'a' => all = true,
        's' => summary = true,
        else => unreachable,
    };
    if (all and summary) return diag.usageMsg("conflicting options");
    const ops: []const []const u8 = if (o.operands().len > 0) o.operands() else &.{"."};
    var path: std.ArrayList(u8) = .empty;
    for (ops) |op| {
        const s = fsx.lstat(op) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        path.clearRetainingCapacity();
        path.appendSlice(diag.gpa, op) catch diag.oom();
        _ = walk(&path, s, true);
    }
    return status;
}
