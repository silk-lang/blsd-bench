//! comm [-123] FILE1 FILE2 (spec/standard.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

var show = [3]bool{ true, true, true };

fn emit(col: usize, line: []const u8) void {
    if (!show[col]) return;
    for (show[0..col]) |s| {
        if (s) stream.byte('\t');
    }
    stream.write(lines.content(line));
    stream.byte('\n');
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    while (o.next("123") catch return 2) |c| show[c - '1'] = false;
    const ops = o.operands();
    if (ops.len < 2) return diag.usageMsg("missing operand");
    if (ops.len > 2) return diag.usage("extra operand: ", ops[2]);
    var data: [2]std.ArrayList(u8) = .{ .empty, .empty };
    for (ops, &data) |op, *d| stream.readOperand(op, d) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    var a = lines.Splitter.init(data[0].items);
    var b = lines.Splitter.init(data[1].items);
    var la = a.next();
    var lb = b.next();
    while (la != null and lb != null) {
        switch (std.mem.order(u8, lines.content(la.?), lines.content(lb.?))) {
            .lt => {
                emit(0, la.?);
                la = a.next();
            },
            .gt => {
                emit(1, lb.?);
                lb = b.next();
            },
            .eq => {
                emit(2, la.?);
                la = a.next();
                lb = b.next();
            },
        }
    }
    while (la) |l| : (la = a.next()) emit(0, l);
    while (lb) |l| : (lb = b.next()) emit(1, l);
    return 0;
}
