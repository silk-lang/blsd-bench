//! tree [-a] [-d] [PATH] (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var all = false;
var dirs_only = false;
var ndirs: u64 = 0;
var nfiles: u64 = 0;

const Shown = struct { name: []const u8, s: fsx.Stat };

fn walk(path: *std.ArrayList(u8), prefix: *std.ArrayList(u8)) void {
    const gpa = diag.gpa;
    var l = fsx.listDir(path.items) catch return;
    defer l.deinit();
    var shown: std.ArrayList(Shown) = .empty;
    defer shown.deinit(gpa);
    for (l.names.items) |n| {
        if (n[0] == '.' and !all) continue;
        const old = fsx.pushChild(path, n);
        defer path.shrinkRetainingCapacity(old);
        const s = fsx.lstat(path.items) catch continue;
        if (dirs_only and !s.isDir()) continue;
        shown.append(gpa, .{ .name = n, .s = s }) catch diag.oom();
    }
    var target: std.ArrayList(u8) = .empty;
    defer target.deinit(gpa);
    for (shown.items, 0..) |e, idx| {
        const last = idx == shown.items.len - 1;
        const old = fsx.pushChild(path, e.name);
        defer path.shrinkRetainingCapacity(old);
        stream.write(prefix.items);
        stream.write(if (last) "└── " else "├── ");
        stream.write(e.name);
        if (e.s.isLink()) {
            target.clearRetainingCapacity();
            fsx.readLink(path.items, &target) catch {};
            stream.write(" -> ");
            stream.write(target.items);
        }
        stream.byte('\n');
        if (e.s.isDir()) {
            ndirs += 1;
            const plen = prefix.items.len;
            defer prefix.shrinkRetainingCapacity(plen);
            prefix.appendSlice(gpa, if (last) "    " else "│   ") catch diag.oom();
            walk(path, prefix);
        } else nfiles += 1;
    }
}

fn summary() void {
    stream.byte('\n');
    stream.writeU64(ndirs);
    stream.write(if (ndirs == 1) " directory" else " directories");
    if (!dirs_only) {
        stream.write(", ");
        stream.writeU64(nfiles);
        stream.write(if (nfiles == 1) " file" else " files");
    }
    stream.byte('\n');
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    while (o.next("ad") catch return 2) |c| switch (c) {
        'a' => all = true,
        'd' => dirs_only = true,
        else => unreachable,
    };
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const root = if (ops.len > 0) ops[0] else ".";
    const rs = fsx.lstat(root) catch null;
    if (rs == null or !rs.?.isDir()) {
        stream.write(root);
        stream.write("  [error opening dir]\n");
        summary();
        return 2;
    }
    stream.write(root);
    stream.byte('\n');
    var path: std.ArrayList(u8) = .empty;
    path.appendSlice(diag.gpa, root) catch diag.oom();
    var prefix: std.ArrayList(u8) = .empty;
    walk(&path, &prefix);
    summary();
    return 0;
}
