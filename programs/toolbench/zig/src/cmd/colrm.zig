//! colrm [START [END]] (spec/full.md section 7): removes byte columns.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const ops = o.operands();
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    var start: ?u64 = null;
    var end: ?u64 = null;
    if (ops.len > 0) {
        start = numconv.parseCount(ops[0]) orelse return diag.usage("invalid number: ", ops[0]);
        if (start.? == 0) return diag.usage("invalid argument: ", ops[0]);
    }
    if (ops.len > 1) {
        end = numconv.parseCount(ops[1]) orelse return diag.usage("invalid number: ", ops[1]);
        if (end.? == 0 or end.? < start.?) return diag.usage("invalid argument: ", ops[1]);
    }
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(diag.gpa);
    stream.readOperand("-", &data) catch |e| {
        diag.fileError("-", e);
        return 2;
    };
    const s = start orelse {
        stream.write(data.items);
        return 0;
    };
    var it = lines.Splitter.init(data.items);
    while (it.next()) |raw| {
        const c = lines.content(raw);
        const keep: usize = @intCast(@min(s - 1, c.len));
        stream.write(c[0..keep]);
        if (end) |e| {
            if (e < c.len) stream.write(c[@intCast(e)..]);
        }
        stream.write(raw[c.len..]);
    }
    return 0;
}
