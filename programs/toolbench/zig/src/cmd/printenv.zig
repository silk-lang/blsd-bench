//! printenv [NAME]... (spec/full.md section 3).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len == 0) {
        for (diag.environ, 0..) |e, i| {
            const entry = std.mem.span(e orelse continue);
            const eq = std.mem.indexOfScalar(u8, entry, '=') orelse continue;
            if (lookupIn(diag.environ[0..i], entry[0..eq]) != null) continue;
            stream.write(entry);
            stream.byte('\n');
        }
        return 0;
    }
    var status: u8 = 0;
    for (ops) |n| {
        if (lookupIn(diag.environ, n)) |v| {
            stream.write(v);
            stream.byte('\n');
        } else status = 1;
    }
    return status;
}

/// The value of the first entry named n (later duplicates are ignored).
fn lookupIn(env: []const ?[*:0]const u8, n: []const u8) ?[]const u8 {
    if (std.mem.indexOfScalar(u8, n, '=') != null) return null;
    for (env) |e| {
        const entry = std.mem.span(e orelse continue);
        if (entry.len > n.len and entry[n.len] == '=' and std.mem.eql(u8, entry[0..n.len], n)) return entry[n.len + 1 ..];
    }
    return null;
}
