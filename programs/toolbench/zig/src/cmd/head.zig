//! head [-n COUNT] [FILE] (spec/m1.md): streams, stops reading after COUNT lines.
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var count: u64 = 10;
    while (o.next("n:") catch return 2) |_| {
        count = numconv.parseCount(o.arg) orelse return diag.usage("invalid number: ", o.arg);
    }
    const ops = o.operands();
    if (ops.len > 1) return diag.usage("extra operand: ", ops[1]);
    const op = if (ops.len > 0) ops[0] else "-";
    const fd = stream.openInput(op) catch |e| {
        diag.fileError(op, e);
        return 2;
    };
    defer stream.closeInput(fd);
    if (count == 0) return 0;
    var r = lines.Reader.init(fd);
    defer r.deinit();
    var k: u64 = 0;
    while (k < count) : (k += 1) {
        const line = r.next() catch |e| {
            diag.fileError(op, e);
            return 2;
        } orelse break;
        stream.write(line);
    }
    return 0;
}
