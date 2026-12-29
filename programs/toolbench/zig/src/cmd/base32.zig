//! base32 [-d] [-w COLS] [FILE] (spec/standard.md)
const std = @import("std");
const codec = @import("../lib/codec.zig");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var decode = false;
    var cols_arg: ?[]const u8 = null;
    while (o.next("dw:") catch return 2) |c| switch (c) {
        'd' => decode = true,
        'w' => cols_arg = o.arg,
        else => unreachable,
    };
    var cols: u64 = 76;
    if (cols_arg) |a| cols = numconv.parseCount(a) orelse return diag.usage("invalid number: ", a);
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    var data: std.ArrayList(u8) = .empty;
    stream.readOperand(op, &data) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    if (decode) {
        var n: usize = 0;
        for (data.items) |b| {
            if (b == '\n' or b == '\r') continue;
            data.items[n] = b;
            n += 1;
        }
        const out = codec.base32Decode(data.items, data.items[0..n]) orelse {
            diag.fileMsg(op, "invalid input");
            return 2;
        };
        stream.write(out);
        return 0;
    }
    if (data.items.len == 0) return 0;
    const text = codec.base32Encode(diag.gpa.alloc(u8, codec.base32EncodedLen(data.items.len)) catch diag.oom(), data.items);
    if (cols == 0) {
        stream.write(text);
        stream.byte('\n');
        return 0;
    }
    var i: usize = 0;
    while (i < text.len) {
        const end: usize = @intCast(@min(@as(u64, text.len), i + cols));
        stream.write(text[i..end]);
        stream.byte('\n');
        i = end;
    }
    return 0;
}
