//! fold [-s] [-w WIDTH] [FILE] (spec/small.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var at_space = false;
    var width_arg: ?[]const u8 = null;
    while (o.next("sw:") catch return 2) |c| switch (c) {
        's' => at_space = true,
        'w' => width_arg = o.arg,
        else => unreachable,
    };
    var width: u64 = 80;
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
    while (r.next() catch |e| {
        diag.fileError(op, e);
        return 2;
    }) |line| {
        var body = lines.content(line);
        const term = line[body.len..];
        while (body.len > width) {
            const w: usize = @intCast(width);
            var cut = w;
            if (at_space) {
                if (std.mem.lastIndexOfScalar(u8, body[0..w], ' ')) |sp| cut = sp + 1;
            }
            stream.write(body[0..cut]);
            stream.byte('\n');
            body = body[cut..];
        }
        stream.write(body);
        stream.write(term);
    }
    return 0;
}
