//! nl [-b a|t] [-w WIDTH] [-s SEP] [FILE] (spec/small.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var style: []const u8 = "t";
    var width_arg: ?[]const u8 = null;
    var sep: []const u8 = "\t";
    while (o.next("b:w:s:") catch return 2) |c| switch (c) {
        'b' => style = o.arg,
        'w' => width_arg = o.arg,
        's' => sep = o.arg,
        else => unreachable,
    };
    const all = std.mem.eql(u8, style, "a");
    if (!all and !std.mem.eql(u8, style, "t")) return diag.usage("invalid argument: ", style);
    var width: u64 = 6;
    if (width_arg) |a| width = numconv.parsePositive(a) orelse return diag.usage("invalid number: ", a);
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    const fd = stream.openInput(op) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    defer stream.closeInput(fd);
    var r = lines.Reader.init(fd);
    defer r.deinit();
    var n: u64 = 0;
    while (r.next() catch |e| {
        diag.fileError(op, e);
        return 2;
    }) |line| {
        if (all or lines.content(line).len > 0) {
            n += 1;
            stream.writeU64Pad(n, width);
            stream.write(sep);
        } else {
            stream.spaces(width + sep.len);
        }
        stream.write(line);
    }
    return 0;
}
