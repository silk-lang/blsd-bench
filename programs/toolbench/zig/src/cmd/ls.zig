//! ls [-a] [-l] [-d] [PATH]... (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var long = false;
var target: std.ArrayList(u8) = .empty;

fn entry(path: []const u8, name: []const u8, s: fsx.Stat) void {
    if (long) {
        stream.write(&s.modeString());
        stream.byte(' ');
        if (s.isDir()) stream.byte('-') else stream.writeU64(s.size);
        stream.byte(' ');
    }
    stream.write(name);
    if (long and s.isLink()) {
        target.clearRetainingCapacity();
        fsx.readLink(path, &target) catch {};
        stream.write(" -> ");
        stream.write(target.items);
    }
    stream.byte('\n');
}

const File = struct { op: []const u8, s: fsx.Stat };

fn fileLess(_: void, a: File, b: File) bool {
    return std.mem.order(u8, a.op, b.op) == .lt;
}

fn opLess(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.order(u8, a, b) == .lt;
}

pub fn main(args: []const []const u8) u8 {
    const gpa = diag.gpa;
    var o = opts.Parser.init(args);
    var all = false;
    var as_file = false;
    while (o.next("ald") catch return 2) |c| switch (c) {
        'a' => all = true,
        'l' => long = true,
        'd' => as_file = true,
        else => unreachable,
    };
    const ops: []const []const u8 = if (o.operands().len > 0) o.operands() else &.{"."};
    var status: u8 = 0;
    var files: std.ArrayList(File) = .empty;
    var dirs: std.ArrayList([]const u8) = .empty;
    for (ops) |op| {
        const s = fsx.lstat(op) catch |e| {
            diag.fileError(op, e);
            status = 2;
            continue;
        };
        if (s.isDir() and !as_file) {
            dirs.append(gpa, op) catch diag.oom();
        } else files.append(gpa, .{ .op = op, .s = s }) catch diag.oom();
    }
    std.sort.pdq(File, files.items, {}, fileLess);
    std.sort.pdq([]const u8, dirs.items, {}, opLess);
    var printed = false;
    for (files.items) |f| {
        entry(f.op, f.op, f.s);
        printed = true;
    }
    var path: std.ArrayList(u8) = .empty;
    for (dirs.items) |d| {
        if (printed) stream.byte('\n');
        printed = true;
        if (ops.len > 1) {
            stream.write(d);
            stream.write(":\n");
        }
        var l = fsx.listDir(d) catch |e| {
            diag.fileError(d, e);
            status = 2;
            continue;
        };
        defer l.deinit();
        for (l.names.items) |name| {
            if (name[0] == '.' and !all) continue;
            path.clearRetainingCapacity();
            path.appendSlice(gpa, d) catch diag.oom();
            _ = fsx.pushChild(&path, name);
            const s = fsx.lstat(path.items) catch |e| {
                diag.fileError(path.items, e);
                status = 2;
                continue;
            };
            entry(path.items, name, s);
        }
    }
    return status;
}
