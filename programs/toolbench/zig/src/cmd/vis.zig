//! vis [-o] [FILE] (spec/full.md section 5).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var octal = false;
    while (o.next("o") catch return 2) |_| octal = true;
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    defer data.deinit(diag.gpa);
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    for (data.items) |b| {
        if (b == '\\') {
            stream.write("\\\\");
        } else if ((b >= 0x20 and b <= 0x7e) or b == '\t' or b == '\n') {
            stream.byte(b);
        } else if (!octal and cEscape(b) != null) {
            stream.byte('\\');
            stream.byte(cEscape(b).?);
        } else {
            stream.byte('\\');
            stream.byte('0' + (b >> 6));
            stream.byte('0' + ((b >> 3) & 7));
            stream.byte('0' + (b & 7));
        }
    }
    return 0;
}

fn cEscape(b: u8) ?u8 {
    return switch (b) {
        0x07 => 'a',
        0x08 => 'b',
        0x0c => 'f',
        0x0b => 'v',
        0x0d => 'r',
        else => null,
    };
}
