//! hex [-d] [FILE] (spec/small.md): lowercase, 32 bytes per line.
const std = @import("std");
const codec = @import("../lib/codec.zig");
const diag = @import("../lib/diag.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var decode = false;
    while (o.next("d") catch return 2) |_| decode = true;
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
            if (std.ascii.isWhitespace(b)) continue;
            data.items[n] = b;
            n += 1;
        }
        const out = codec.hexDecode(data.items, data.items[0..n]) orelse {
            diag.fileMsg(op, "invalid input");
            return 2;
        };
        stream.write(out);
        return 0;
    }
    var line: [65]u8 = undefined;
    line[64] = '\n';
    var i: usize = 0;
    while (i < data.items.len) : (i += 32) {
        const chunk = data.items[i..@min(i + 32, data.items.len)];
        const text = codec.hexEncode(&line, chunk);
        stream.write(text);
        stream.byte('\n');
    }
    return 0;
}
