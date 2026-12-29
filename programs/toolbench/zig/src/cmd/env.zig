//! env [-i] [-u NAME]... [NAME=VALUE]... (spec/standard.md): prints the result, runs nothing.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

fn nameOf(entry: []const u8) []const u8 {
    return entry[0 .. std.mem.indexOfScalar(u8, entry, '=') orelse entry.len];
}

fn entryLess(_: void, a: []const u8, b: []const u8) bool {
    return std.mem.order(u8, nameOf(a), nameOf(b)) == .lt;
}

fn set(env: *std.ArrayList([]const u8), entry: []const u8) void {
    for (env.items) |*e| if (std.mem.eql(u8, nameOf(e.*), nameOf(entry))) {
        e.* = entry;
        return;
    };
    env.append(diag.gpa, entry) catch diag.oom();
}

pub fn main(args: []const []const u8) u8 {
    const gpa = diag.gpa;
    var o = opts.Parser.init(args);
    var clear = false;
    var unset: std.ArrayList([]const u8) = .empty;
    while (o.next("iu:") catch return 2) |c| switch (c) {
        'i' => clear = true,
        'u' => unset.append(gpa, o.arg) catch diag.oom(),
        else => unreachable,
    };
    // NAME=VALUE entries; a later entry with the same name replaces an earlier one.
    var env: std.ArrayList([]const u8) = .empty;
    if (!clear) for (diag.environ) |p| set(&env, std.mem.span(p.?));
    for (unset.items) |name| {
        for (env.items, 0..) |e, i| if (std.mem.eql(u8, nameOf(e), name)) {
            _ = env.orderedRemove(i);
            break;
        };
    }
    for (o.operands()) |op| {
        const eq = std.mem.indexOfScalar(u8, op, '=') orelse return diag.usage("invalid argument: ", op);
        if (eq == 0) return diag.usage("invalid argument: ", op);
        set(&env, op);
    }
    const entries = env.items;
    std.sort.pdq([]const u8, entries, {}, entryLess);
    for (entries) |e| {
        stream.write(e);
        stream.byte('\n');
    }
    return 0;
}
